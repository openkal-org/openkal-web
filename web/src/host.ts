// Whoever has the page, an app with a web view for instance: it starts programs of the machine in terminals of its own,
// and keeps the user's secrets (docs/spec/host.md).
import { frame, readFrame, readNumber32 } from "./carrier.ts";
import type { End, Machine, Program, Secrets, Terminal } from "./machine.ts";

const kStart = 1, kBytes = 2, kSize = 3, kOver = 4, kTaken = 5, kSecret = 6, kHello = 7, kNoted = 8;
const kByItself = 0, kByAnother = 1, kNotBegun = 2;
const kNotFound = 9; // openkal's
/** Milliseconds between two tries to reach the host: the first, and the most. */
const kSoon = 250, kLate = 4000;

const words = new TextEncoder();
const text = (bytes: Uint8Array | string) => {
  const given = typeof bytes === "string" ? words.encode(bytes) : bytes;
  const whole = new Uint8Array(4 + given.length);
  new DataView(whole.buffer).setUint32(0, given.length, true);
  whole.set(given, 4);
  return whole;
};

/** Reads what a frame holds, one after the other. */
class Reader {
  #rest: Uint8Array;
  constructor(bytes: Uint8Array) {
    this.#rest = bytes;
  }
  #take(size: number) {
    if (size > this.#rest.length) throw new Error("the host says less than it announced");
    const taken = this.#rest.subarray(0, size);
    this.#rest = this.#rest.subarray(size);
    return taken;
  }
  number = () => readNumber32(this.#take(4));
  short = () => {
    const [low, high] = this.#take(2);
    return low | (high << 8);
  };
  text = () => new TextDecoder().decode(this.#take(this.number()));
  texts = () => Array.from({ length: this.number() }, this.text);
}

/** A program in a terminal the host shows. */
interface Open {
  /** Both take a moment to be made; what the host says of them meanwhile waits for it. */
  terminal: Promise<Terminal>;
  program: Promise<Program>;
  /** How many bytes it showed, and how many of them the host has. */
  shown: number;
  taken: number;
  /** What the host does not have yet, and who is to know when it does. */
  kept: { from: number; bytes: Uint8Array; taken: () => void }[];
  /** The host has all of it. */
  all?: Promise<void>;
  over?: Uint8Array;
  /** The host said how much it has, since it was connected. */
  isThere: boolean;
}

export class Host {
  /** For the machine (`MachineOptions.secrets'). */
  readonly secrets: Secrets = {
    get: async (service, account) => {
      const { error, secret } = await this.#asks(0, service, account);
      if (error === kNotFound) return undefined;
      if (error) throw new Error(`the store refused it (${error})`);
      return secret;
    },
    put: async (service, account, secret) => {
      const { error } = await this.#asks(1, service, account, secret);
      if (error) throw new Error(`the store refused it (${error})`);
    },
    remove: async (service, account) => {
      const { error } = await this.#asks(2, service, account);
      if (error && error !== kNotFound) throw new Error(`the store refused it (${error})`);
      return !error;
    },
  };
  readonly #url: string;
  readonly #open = new Map<number, Open>();
  readonly #questions = new Map<number, PromiseWithResolvers<{ error: number; secret: Uint8Array }>>();
  #question = 0;
  #machine: Machine | undefined;
  #socket: WebSocket | undefined;
  #pause = kSoon;
  #isClosed = false;

  /** `url' is the host's WebSocket, beside the page. */
  constructor(url: string) {
    this.#url = url;
    this.#connect();
  }

  /** From here on the host may start programs of the machine. */
  serve(machine: Machine) {
    this.#machine = machine;
    this.#greet();
  }

  /** What the host started goes on, and nobody shows it. */
  close() {
    this.#isClosed = true;
    this.#socket?.close();
  }

  /** Says something to whoever looks after the page (`MachineOptions.noted'). */
  note = (what: string) => this.#send(frame(kNoted, 0, text(what)));

  #connect() {
    const socket = new WebSocket(this.#url, "openkal-host");
    socket.binaryType = "arraybuffer";
    socket.onopen = () => {
      this.#pause = kSoon;
      this.#socket = socket;
      this.#greet();
    };
    socket.onmessage = ({ data }: MessageEvent) => this.#heard(new Uint8Array(data));
    socket.onclose = () => {
      this.#socket = undefined;
      for (const open of this.#open.values()) open.isThere = false;
      for (const { reject } of this.#questions.values()) reject(new Error("the host is away"));
      this.#questions.clear();
      if (this.#isClosed) return;
      setTimeout(() => this.#connect(), this.#pause);
      this.#pause = Math.min(this.#pause * 2, kLate);
    };
  }

  #greet() {
    if (this.#machine) this.#send(frame(kHello, 0, new Uint8Array(new Uint32Array(this.#open.keys()).buffer)));
  }

  #send(message: Uint8Array<ArrayBuffer>) {
    this.#socket?.send(message);
  }

  #heard(message: Uint8Array) {
    const { op, way: number, rest } = readFrame(message);
    const open = this.#open.get(number), read = new Reader(rest);
    switch (op) {
      case kStart: return void this.#start(number, read);
      case kBytes: return void open?.terminal.then((terminal) => terminal.type(rest.slice()), () => {});
      case kSize: return void open?.terminal.then((terminal) => terminal.resize(read.short(), read.short()), () => {});
      case kOver: return void open?.program.then((program) => program.end(), () => {});
      case kTaken: return open && this.#taken(number, open, read.number() + read.number() * 2 ** 32);
      case kSecret: {
        const question = this.#questions.get(number);
        this.#questions.delete(number);
        question?.resolve({ error: rest[0], secret: rest.slice(1) });
      }
    }
  }

  async #start(number: number, read: Reader) {
    const machine = this.#machine!;
    const [path, directory, given, settings, columns, rows] =
      [read.text(), read.text(), read.texts(), read.texts(), read.short(), read.short()];
    const variables = Object.fromEntries(settings.map((setting) => {
      const at = setting.indexOf("=");
      return [setting.slice(0, at), setting.slice(at + 1)];
    }));
    const terminal = machine.terminal(columns, rows, (bytes) => this.#shown(number, open, bytes));
    const program = terminal.then((terminal) => machine.run({ module: path, arguments: given, variables, directory, terminal }));
    const open: Open = { terminal, program, shown: 0, taken: 0, kept: [], isThere: true };
    this.#open.set(number, open);
    let how = kNotBegun, end: End = { status: 0, terminated: false };
    try {
      end = await (await program).ended;
      how = end.terminated ? kByAnother : kByItself;
    } catch (error) {
      end.failure = error instanceof Error ? error.message : String(error);
    }
    const status = new Uint8Array(4);
    new DataView(status.buffer).setInt32(0, end.status, true);
    await open.all;
    void terminal.then((terminal) => terminal.close(), () => {});
    open.over = frame(kOver, number, new Uint8Array([how]), status, text(end.failure ?? ""));
    if (open.isThere) this.#over(number, open);
  }

  #over(number: number, open: Open) {
    this.#send(open.over as Uint8Array<ArrayBuffer>);
    this.#open.delete(number);
  }

  /** The program goes on when the host has the bytes. */
  #shown(number: number, open: Open, bytes: Uint8Array): Promise<void> {
    return open.all = new Promise((taken) => {
      open.kept.push({ from: open.shown, bytes, taken });
      open.shown += bytes.length;
      if (open.isThere) this.#send(frame(kBytes, number, bytes));
    });
  }

  #taken(number: number, open: Open, count: number) {
    open.taken = count;
    while (open.kept.length && open.kept[0].from + open.kept[0].bytes.length <= count) open.kept.shift()!.taken();
    if (open.isThere) return;
    // The host came again, and says what it has.
    open.isThere = true;
    for (const { from, bytes } of open.kept)
      this.#send(frame(kBytes, number, bytes.subarray(Math.max(0, count - from))));
    if (open.over) this.#over(number, open);
  }

  #asks(operation: number, service: string, account: string, secret: Uint8Array = new Uint8Array(0)) {
    const answer = Promise.withResolvers<{ error: number; secret: Uint8Array }>();
    if (!this.#socket) return Promise.reject(new Error("the host is away"));
    const number = ++this.#question;
    this.#questions.set(number, answer);
    this.#send(frame(kSecret, number, new Uint8Array([operation]), text(service), text(account), secret));
    return answer.promise;
  }
}
