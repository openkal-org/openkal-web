// The TLS end of the page's network: the server's side, for a program that connects where the page answers
// itself. It is a module of its own (modules/tls), instantiated where programs connect. Bytes go in and bytes
// come out; what they say is the caller's.

/** What comes of a connection. Each may call the connection again; none is called after its `close'. */
export interface TlsEvents {
  /** For the program, encrypted. */
  out(bytes: Uint8Array): void;
  /** What the program said, in the clear. */
  came(bytes: Uint8Array): void;
  /** The program says no more (close_notify). It still hears. */
  finished(): void;
  /** The connection is over; an alert was given to `out' where there is one. */
  failed(why: string): void;
}

/** Bytes given are the caller's again when the call returns, and are not to be changed before. */
export interface TlsEnd {
  /** The host the program asked for, once it said so. */
  readonly host: string | undefined;
  /** From the program, encrypted, cut anywhere. */
  take(bytes: Uint8Array): void;
  /** To the program, in the clear, of any length. What is written before the handshake is over is kept until it is. */
  write(bytes: Uint8Array): void;
  /** Nothing more is written: close_notify. */
  finish(): void;
  /** It is over, and its memory is given back. Every end is closed, one that failed too. */
  close(): void;
}

/** What the module exports (modules/tls/src/tls.cpp). A connection is an address in its memory. */
interface Exports {
  memory: WebAssembly.Memory;
  _initialize(): void;
  tls_staging(): number;
  tls_staging_size(): number;
  tls_start(): number;
  tls_authority(): number;
  tls_open(size: number): number;
  tls_take(connection: number, size: number): void;
  tls_write(connection: number, size: number): void;
  tls_finish(connection: number): void;
  tls_report(connection: number): number;
  tls_taken(connection: number): void;
  tls_close(connection: number): void;
}

/** What a report's `events' says. */
const kFinished = 1, kFailed = 2;
/** What `getRandomValues' gives at a time at most. */
const kMostRandom = 65536;

export class Tls {
  readonly #exports: Exports;
  readonly #staging: number;
  readonly #room: number;
  /** The certificate programs are to trust, as PEM. */
  readonly authority: string;

  constructor(module: WebAssembly.Module) {
    let memory: WebAssembly.Memory;
    const env = {
      random: (to: number, size: number) => {
        for (let done = 0; done < size; done += kMostRandom)
          crypto.getRandomValues(new Uint8Array(memory.buffer as ArrayBuffer, (to >>> 0) + done, Math.min(size - done, kMostRandom)));
      },
      now: () => Date.now() / 1000,
      emscripten_notify_memory_growth: () => {},
    };
    this.#exports = new WebAssembly.Instance(module, { env }).exports as unknown as Exports;
    memory = this.#exports.memory;
    this.#exports._initialize();
    const error = this.#exports.tls_start();
    if (error !== 0) throw new Error(`the page's TLS did not start: ${error}`);
    this.#staging = this.#exports.tls_staging() >>> 0;
    this.#room = this.#exports.tls_staging_size();
    this.authority = this.#text(this.#exports.tls_authority());
  }

  /** How much memory the module has, in bytes. It grows with the connections there are at once, and keeps it. */
  get size(): number {
    return this.#exports.memory.buffer.byteLength;
  }

  /** A program's connection; `address' is the name for a client that says none. */
  open(address: string, to: TlsEvents): TlsEnd {
    const name = new TextEncoder().encode(address);
    // A longer one is no host's name: the module has none then, as it has for one that is too long.
    const size = name.length <= this.#room ? name.length : 0;
    this.#put(name.subarray(0, size));
    const connection = this.#exports.tls_open(size) >>> 0;
    if (!connection) throw new Error("the page's TLS has no memory for another connection");
    return new End(this.#exports, connection, to, this.#room, (bytes) => this.#put(bytes), (at) => this.#text(at));
  }

  #put(bytes: Uint8Array) {
    new Uint8Array(this.#exports.memory.buffer).set(bytes, this.#staging);
  }

  /** What is at an address, up to its zero. */
  #text(at: number): string {
    const bytes = new Uint8Array(this.#exports.memory.buffer);
    return new TextDecoder().decode(bytes.slice(at >>> 0, bytes.indexOf(0, at >>> 0)));
  }
}

class End implements TlsEnd {
  readonly #exports: Exports;
  /** 0 once the module has it no more. */
  #connection: number;
  readonly #to: TlsEvents;
  readonly #room: number;
  readonly #put: (bytes: Uint8Array) => void;
  readonly #text: (at: number) => string;
  #isClosed = false;
  #host: string | undefined;

  constructor(exports: Exports, connection: number, to: TlsEvents, room: number,
              put: (bytes: Uint8Array) => void, text: (at: number) => string) {
    this.#exports = exports;
    this.#connection = connection;
    this.#to = to;
    this.#room = room;
    this.#put = put;
    this.#text = text;
  }

  get host(): string | undefined {
    return this.#host;
  }

  take(bytes: Uint8Array) {
    this.#give(bytes, this.#exports.tls_take);
  }

  write(bytes: Uint8Array) {
    this.#give(bytes, this.#exports.tls_write);
  }

  finish() {
    if (!this.#connection) return;
    this.#exports.tls_finish(this.#connection);
    this.#tell();
  }

  close() {
    this.#isClosed = true;
    this.#release();
  }

  // In parts, and what each brought is handed on before the next: neither side has all of it at once.
  #give(bytes: Uint8Array, call: (connection: number, size: number) => void) {
    for (let done = 0; done < bytes.length && this.#connection; done += this.#room) {
      const part = bytes.subarray(done, done + this.#room);
      this.#put(part);
      call(this.#connection, part.length);
      this.#tell();
    }
  }

  #release() {
    if (this.#connection) this.#exports.tls_close(this.#connection);
    this.#connection = 0;
  }

  // Everything is taken out of the module first: what is called may call the connection again.
  #tell() {
    const connection = this.#connection;
    if (!connection) return;
    const { buffer } = this.#exports.memory;
    const report = new Uint32Array(buffer, this.#exports.tls_report(connection) >>> 0, 7);
    const [outAt, outSize, cameAt, cameSize, events, hostAt, whyAt] = report;
    const out = outSize ? new Uint8Array(buffer, outAt, outSize).slice() : undefined;
    const came = cameSize ? new Uint8Array(buffer, cameAt, cameSize).slice() : undefined;
    this.#host ??= this.#text(hostAt) || undefined;
    const why = events & kFailed ? this.#text(whyAt) : undefined;
    this.#exports.tls_taken(connection);
    // One that failed has no more use for its memory, whether or not it is closed.
    if (why !== undefined) this.#release();
    if (out && !this.#isClosed) this.#to.out(out);
    if (came && !this.#isClosed) this.#to.came(came);
    if (events & kFinished && !this.#isClosed) this.#to.finished();
    if (why !== undefined && !this.#isClosed) this.#to.failed(why);
  }
}
