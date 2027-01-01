// The names that programs ask for where the page is their network. A page cannot look a name up, and need not: every name has
// an address here that is nobody's (198.18.0.0/15, RFC 2544), and by it the page knows at a connection which name was meant.

/** The name server that programs ask: it is at an address of the same range. */
export const kServer = "198.18.0.1";
/** Names have the addresses from 198.18.1.0 on. */
const kRange = 198 * 2 ** 24 + 18 * 2 ** 16, kFirst = 256, kMost = 2 ** 17 - kFirst;
const kLongest = 253, kHead = 12;
/** Of a question, and of the answer to it (RFC 1035). */
const kA = 1, kAaaa = 28, kInternet = 1;
const kFine = 0, kNoServer = 2, kNoName = 3, kNotHere = 4;
/** Seconds a program may keep an answer: a name has its address as long as there is the page. */
const kKept = 3600;

const numberOf = (address: Uint8Array) => (address[0] * 2 ** 24 + address[1] * 2 ** 16 + address[2] * 256 + address[3]) - kRange;

/** Whether an address is one that the page gave a name. */
export const isOfPage = (address: Uint8Array) => address.length === 4 && numberOf(address) >= 0 && numberOf(address) < 2 ** 17;

export class Names {
  readonly #numbers = new Map<string, number>();
  readonly #names: string[] = [];

  /** The name that an address was given for. */
  at(address: Uint8Array): string | undefined {
    return address.length === 4 ? this.#names[numberOf(address) - kFirst] : undefined;
  }

  /** What is said to a question, as both are in a datagram; nothing to what is none. */
  answer(asked: Uint8Array): Uint8Array<ArrayBuffer> | undefined {
    const view = new DataView(asked.buffer, asked.byteOffset, asked.byteLength);
    if (asked.length < kHead || view.getUint16(2) & 0x8000) return undefined;
    const isQuestion = !(view.getUint16(2) & 0x7800) && view.getUint16(4) === 1;
    const question = isQuestion ? this.#read(asked) : undefined;
    if (!question) return this.#say(asked, kHead, isQuestion ? kNoName : kNotHere);
    const { name, type, of, end } = question;
    if (of !== kInternet) return this.#say(asked, end, kNotHere);
    if (name === "localhost" || name.endsWith(".localhost"))
      return this.#say(asked, end, kFine, type === kA ? new Uint8Array([127, 0, 0, 1]) : type === kAaaa ? new Uint8Array(16).with(15, 1) : undefined);
    // A name of one word is nobody's outside of a local network, where a page does not reach.
    if (!name.includes(".")) return this.#say(asked, end, kNoName);
    if (type !== kA) return this.#say(asked, end, kFine);
    let number = this.#numbers.get(name);
    if (number === undefined) {
      if (this.#names.length === kMost) return this.#say(asked, end, kNoServer);
      number = this.#names.push(name) - 1;
      this.#numbers.set(name, number);
    }
    const at = kRange + kFirst + number;
    return this.#say(asked, end, kFine, new Uint8Array([at >>> 24, at >>> 16, at >>> 8, at]));
  }

  #read(asked: Uint8Array) {
    const labels: string[] = [];
    let at = kHead;
    for (let size; (size = asked[at]); at += 1 + size) {
      if (size > 63 || at + size >= asked.length) return undefined;
      const label = new TextDecoder("latin1").decode(asked.subarray(at + 1, at + 1 + size)).toLowerCase();
      if (!/^[a-z0-9_-]+$/.test(label)) return undefined;
      labels.push(label);
    }
    const name = labels.join("."), end = at + 5;
    if (!name || name.length > kLongest || end > asked.length) return undefined;
    return { name, end, type: asked[at + 1] * 256 + asked[at + 2], of: asked[at + 3] * 256 + asked[at + 4] };
  }

  /** The question again, up to `end', and the address where there is one. */
  #say(asked: Uint8Array, end: number, how: number, address?: Uint8Array): Uint8Array<ArrayBuffer> {
    const said = new Uint8Array(end + (address ? kHead + address.length : 0)), view = new DataView(said.buffer);
    said.set(asked.subarray(0, end));
    // It is an answer, of whoever has the names, who would ask others as well; whether that was wanted stays as it was.
    view.setUint16(2, 0x8480 | view.getUint16(2) & 0x0100 | how);
    view.setUint16(4, end > kHead ? 1 : 0);
    view.setUint16(6, address ? 1 : 0);
    view.setUint32(8, 0);
    if (!address) return said;
    view.setUint16(end, 0xc000 | kHead); // the name that was asked for
    view.setUint16(end + 2, address.length === 4 ? kA : kAaaa);
    view.setUint16(end + 4, kInternet);
    view.setUint32(end + 6, kKept);
    view.setUint16(end + 10, address.length);
    said.set(address, end + kHead);
    return said;
  }
}
