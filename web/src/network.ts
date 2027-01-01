// What goes out of the page and comes in, between the kernel's ways and the carrier.
import { Carrier, kDatagram, kStream, kWindow, type Address, type Ways } from "./carrier.ts";
import type { Kernel } from "./kernel.ts";

/** `page::Way::State' in src/page.cppm. */
const kOpening = 1, kOpened = 2, kLetters = 3, kOver = 4;
const kSome = 65536;
const kAddress = 32;
/** Milliseconds between two tries to reach the carrier: the first, and the most. */
const kSoon = 250, kLate = 4000;

interface Way {
  /** How much may still be sent before the other side takes some. */
  room: number;
  /** What came and the program had no room for yet. */
  came: Uint8Array[];
  finishedOut: boolean;
  finishedIn: boolean;
}

export class Network implements Ways {
  readonly #kernel: Kernel;
  readonly #ways = new Map<number, Way>();
  readonly #buffer: number;
  readonly #address: number;
  readonly #url: string;
  readonly #there: (servers: string[]) => void;
  #carrier!: Carrier;
  /** Until it is tried again, where the carrier is gone. */
  #pause = kSoon;
  readonly #gone: () => void;
  #isThere = true;

  /** `there' is told the name servers each time that the carrier comes, and `gone' is told each time that it goes. */
  constructor(kernel: Kernel, url: string, there: (servers: string[]) => void, gone: () => void) {
    this.#kernel = kernel;
    this.#url = url;
    this.#there = there;
    this.#gone = gone;
    this.#buffer = kernel.exports.page_take(kSome) >>> 0;
    this.#address = kernel.exports.page_take(kAddress) >>> 0;
    // What is asked for before the carrier came waits for it.
    kernel.exports.page_network(1);
    this.#connect();
  }

  #connect() {
    this.#carrier = new Carrier(this.#url, this, (servers) => {
      this.#pause = kSoon;
      this.#isThere = true;
      this.#kernel.exports.page_network(1);
      this.#there(servers);
    }, () => this.#lost());
  }

  /** The kernel says that a way has something to carry, or to end. */
  stirred(number: number) {
    const state = this.#kernel.exports.page_way(number, this.#address);
    let way = this.#ways.get(number);
    if (state === kOver) return this.#end(number);
    if (!way) {
      if (state !== kOpening && state !== kLetters) return;
      // The kernel let it be asked for before it was told that the carrier is gone: nobody would answer.
      if (!this.#isThere) return this.#refuse(number);
      way = { room: kWindow, came: [], finishedOut: false, finishedIn: false };
      this.#ways.set(number, way);
      this.#carrier.open(number, state === kLetters ? kDatagram : kStream, this.#readAddress());
    }
    if (state === kOpened) this.#pump(number, way);
    if (state === kLetters)
      for (;;) {
        const size = this.#kernel.exports.page_way_letter(number, this.#buffer, kSome, this.#address);
        if (size < 0) break;
        this.#carrier.letter(number, this.#kernel.bytes(this.#buffer, size), this.#readAddress());
      }
  }

  #pump(number: number, way: Way) {
    const { exports } = this.#kernel;
    while (way.room > 0 && !way.finishedOut) {
      const size = exports.page_way_take(number, this.#buffer, Math.min(kSome, way.room));
      if (size === 0) break;
      if (size < 0) {
        way.finishedOut = true;
        this.#carrier.finish(number);
        break;
      }
      way.room -= size;
      this.#carrier.bytes(number, this.#kernel.bytes(this.#buffer, size));
    }
    while (way.came.length) {
      const [bytes] = way.came;
      const some = bytes.subarray(0, kSome);
      this.#kernel.bytes(this.#buffer, some.length).set(some);
      const taken = exports.page_way_give(number, this.#buffer, some.length) >>> 0;
      if (taken) this.#carrier.room(number, taken);
      if (taken === bytes.length) way.came.shift();
      else way.came[0] = bytes.subarray(taken);
      if (taken < some.length) break;
    }
    if (way.finishedIn && !way.came.length) exports.page_way_finished(number);
    if (way.finishedOut && (way.finishedIn && !way.came.length || exports.page_way_unheard(number)))
      this.#end(number);
  }

  /** It is over, whether it was open or still to be opened. */
  #refuse(number: number) {
    const kIo = 3;
    this.#kernel.exports.page_way_opened(number, kIo, this.#address);
    this.#kernel.exports.page_way_finished(number);
    this.#kernel.exports.page_way_end(number);
  }

  #end(number: number) {
    if (this.#ways.delete(number)) this.#carrier.close(number);
    this.#kernel.exports.page_way_end(number);
  }

  opened(number: number, error: number, local: Address) {
    this.#writeAddress(local);
    this.#kernel.exports.page_way_opened(number, error, this.#address);
    if (error) this.#ways.delete(number);
    else this.stirred(number);
  }

  came(number: number, bytes: Uint8Array) {
    const way = this.#ways.get(number);
    if (!way) return;
    way.came.push(bytes);
    this.#pump(number, way);
  }

  room(number: number, bytes: number) {
    const way = this.#ways.get(number);
    if (!way) return;
    way.room += bytes;
    this.#pump(number, way);
  }

  finished(number: number) {
    const way = this.#ways.get(number);
    if (!way) return;
    way.finishedIn = true;
    this.#pump(number, way);
  }

  letter(number: number, bytes: Uint8Array, from: Address) {
    if (!this.#ways.has(number) || bytes.length > kSome) return;
    this.#kernel.bytes(this.#buffer, bytes.length).set(bytes);
    this.#writeAddress(from);
    this.#kernel.exports.page_way_came(number, this.#buffer, bytes.length, this.#address);
  }

  // Whoever carried is gone: what was open ends, and nothing is opened until somebody carries again. An app that was
  // suspended has lost its sockets, and listens again when it goes on.
  #lost() {
    this.#kernel.exports.page_network(0);
    for (const number of [...this.#ways.keys()]) this.#refuse(number);
    this.#ways.clear();
    if (this.#isThere) this.#gone();
    this.#isThere = false;
    setTimeout(() => this.#connect(), this.#pause);
    this.#pause = Math.min(this.#pause * 2, kLate);
  }

  #readAddress(): Address {
    const bytes = this.#kernel.bytes(this.#address, kAddress).slice();
    const view = new DataView(bytes.buffer);
    return { bytes: bytes.slice(0, view.getUint32(24, true)), port: view.getUint32(28, true) };
  }

  #writeAddress({ bytes, port }: Address) {
    const whole = new Uint8Array(kAddress);
    whole.set(bytes);
    const view = new DataView(whole.buffer);
    view.setUint32(24, bytes.length, true);
    view.setUint32(28, port, true);
    this.#kernel.bytes(this.#address, kAddress).set(whole);
  }
}
