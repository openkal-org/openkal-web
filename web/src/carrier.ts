// The page's way to the network: somebody at the other end of a WebSocket who opens connections and sends
// datagrams for it (docs/spec/carrier.md). A page has no sockets of its own.

/** An address as the kernel lays it out: 24 bytes, how many of them count, and a port. */
export interface Address {
  bytes: Uint8Array;
  port: number;
}

/** What comes back for one connection, or for one datagram endpoint. */
export interface Ways {
  opened(way: number, error: number, local: Address): void;
  came(way: number, bytes: Uint8Array): void;
  /** So many more bytes may be sent. */
  room(way: number, bytes: number): void;
  finished(way: number): void;
  letter(way: number, bytes: Uint8Array, from: Address): void;
}

/** Whoever reaches what is outside for the page: somebody at the other end of a WebSocket, or the page itself. */
export interface Exit {
  /** A connection to an address, or an endpoint for datagrams at one. `Ways.opened' answers the first. */
  open(way: number, kind: number, to: Address): void;
  bytes(way: number, bytes: Uint8Array): void;
  /** The program took so many bytes of what came. */
  room(way: number, bytes: number): void;
  /** It sends nothing more; and the way is over, with what is under way for it. */
  finish(way: number): void;
  close(way: number): void;
  letter(way: number, bytes: Uint8Array, to: Address): void;
}

export const kOpen = 1, kBytes = 2, kFinish = 3, kClose = 4, kRoom = 5, kLetter = 6, kHello = 7;
export const kStream = 0, kDatagram = 1;
/** Bytes that may be on their way before the other side says that it took some. */
export const kWindow = 1 << 20;

const kHead = 5;

export function frame(op: number, way: number, ...parts: Uint8Array[]): Uint8Array<ArrayBuffer> {
  const size = parts.reduce((all, part) => all + part.length, kHead);
  const bytes = new Uint8Array(size);
  bytes[0] = op;
  new DataView(bytes.buffer).setUint32(1, way, true);
  let at = kHead;
  for (const part of parts) {
    bytes.set(part, at);
    at += part.length;
  }
  return bytes;
}

export function readFrame(bytes: Uint8Array): { op: number; way: number; rest: Uint8Array } {
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  return { op: bytes[0], way: view.getUint32(1, true), rest: bytes.subarray(kHead) };
}

export const number32 = (value: number) => {
  const bytes = new Uint8Array(4);
  new DataView(bytes.buffer).setUint32(0, value, true);
  return bytes;
};
export const readNumber32 = (bytes: Uint8Array) =>
  new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength).getUint32(0, true);

/** An address in a frame: its length, its bytes, its port. */
export const writeAddress = ({ bytes, port }: Address) =>
  new Uint8Array([bytes.length, ...bytes, port & 0xff, port >> 8]);
export function readAddress(from: Uint8Array): { address: Address; rest: Uint8Array } {
  const size = from[0];
  const bytes = from.slice(1, 1 + size);
  const port = from[1 + size] | (from[2 + size] << 8);
  return { address: { bytes, port }, rest: from.subarray(3 + size) };
}

/** Milliseconds. */
const kPatience = 10_000;

export class Carrier implements Exit {
  #socket: WebSocket;
  #waiting: Uint8Array<ArrayBuffer>[] | undefined = [];
  #late: ReturnType<typeof setTimeout>;

  /**
   * `there' is told the name servers of the system it runs on; `lost', once, that it is gone or never came. One that has not
   * greeted by `kPatience' does not come: a browser may wait for minutes, and WebKit without end for a port it does not use.
   */
  constructor(url: string, ways: Ways, there: (servers: string[]) => void, lost: () => void) {
    this.#late = setTimeout(() => {
      this.end();
      lost();
    }, kPatience);
    this.#socket = new WebSocket(url, "openkal-carrier");
    this.#socket.binaryType = "arraybuffer";
    this.#socket.onopen = () => {
      for (const message of this.#waiting ?? []) this.#socket.send(message);
      this.#waiting = undefined;
    };
    this.#socket.onclose = () => {
      clearTimeout(this.#late);
      lost();
    };
    this.#socket.onmessage = (event: MessageEvent) => {
      const { op, way, rest } = readFrame(new Uint8Array(event.data));
      switch (op) {
        case kHello:
          clearTimeout(this.#late);
          return there(JSON.parse(new TextDecoder().decode(rest)).nameservers);
        case kOpen: return ways.opened(way, rest[0], readAddress(rest.subarray(1)).address);
        case kBytes: return ways.came(way, rest);
        case kRoom: return ways.room(way, readNumber32(rest));
        case kFinish: return ways.finished(way);
        case kLetter: {
          const { address, rest: bytes } = readAddress(rest);
          return ways.letter(way, bytes, address);
        }
      }
    };
  }

  /** It is not needed any more, and says nothing more. */
  end() {
    clearTimeout(this.#late);
    this.#socket.onopen = this.#socket.onmessage = this.#socket.onclose = null;
    this.#socket.close();
  }

  #send(bytes: Uint8Array<ArrayBuffer>) {
    if (this.#waiting) this.#waiting.push(bytes);
    else if (this.#socket.readyState === WebSocket.OPEN) this.#socket.send(bytes);
  }

  open(way: number, kind: number, to: Address) {
    this.#send(frame(kOpen, way, new Uint8Array([kind]), writeAddress(to)));
  }
  bytes(way: number, bytes: Uint8Array) { this.#send(frame(kBytes, way, bytes)); }
  room(way: number, bytes: number) { this.#send(frame(kRoom, way, number32(bytes))); }
  finish(way: number) { this.#send(frame(kFinish, way)); }
  close(way: number) { this.#send(frame(kClose, way)); }
  letter(way: number, bytes: Uint8Array, to: Address) {
    this.#send(frame(kLetter, way, writeAddress(to), bytes));
  }
}
