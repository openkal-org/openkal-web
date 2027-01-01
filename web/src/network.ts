// What goes out of the page and comes in, between the kernel's ways and whoever has the network: a carrier, or the page itself.
import { Carrier, kDatagram, kStream, kWindow, type Address, type Exit, type Ways } from "./carrier.ts";
import type { Kernel } from "./kernel.ts";
import { isOfPage } from "./names.ts";
import { PageNetwork, type PageNetworkOptions } from "./page-network.ts";

/** `okal::control::Way::State'. */
const kOpening = 1, kOpened = 2, kLetters = 3, kOver = 4;
const kSome = 65536;
const kAddress = 32;
/** Milliseconds between two tries to reach the carrier: the first, and the most. */
const kSoon = 250, kLate = 4000;

interface Way {
  exit: Exit;
  /** How much may still be sent before the other side takes some. */
  room: number;
  /** What came and the program had no room for yet. */
  came: Uint8Array[];
  finishedOut: boolean;
  finishedIn: boolean;
}

export interface NetworkOptions {
  /** Where somebody carries: a WebSocket's address. */
  carrier?: string;
  /** What the page needs to be the network itself, where nobody carries. */
  page?: PageNetworkOptions;
  /** Is told the name servers each time that they are others. */
  there(servers: string[]): void;
  /** Is told each time that whoever carried is gone. */
  gone(): void;
}

export class Network implements Ways {
  readonly #kernel: Kernel;
  readonly #ways = new Map<number, Way>();
  readonly #buffer: number;
  readonly #address: number;
  readonly #options: NetworkOptions;
  readonly #page?: PageNetwork;
  /** Who carries; at the beginning somebody who did not say so yet, and what is asked for meanwhile waits for it. */
  #carrier?: Carrier;
  /** Where, also while nobody does: until it is tried again there. */
  #url?: string;
  #pause = kSoon;
  #later?: ReturnType<typeof setTimeout>;
  #isToldGone = false;

  constructor(kernel: Kernel, options: NetworkOptions) {
    this.#kernel = kernel;
    this.#options = options;
    this.#buffer = kernel.exports.page_take(kSome) >>> 0;
    this.#address = kernel.exports.page_take(kAddress) >>> 0;
    if (options.page) this.#page = new PageNetwork(options.page, this);
    this.#url = options.carrier;
    if (this.#url) this.#carrier = this.#reach(this.#url, () => {}, () => {});
    else if (this.#page) options.there(this.#page.servers);
    kernel.exports.page_network(this.#carrier || this.#page ? 1 : 0);
  }

  /** The certificate that programs are to trust as well, where the page is the network or may come to be. */
  get authority(): string | undefined {
    return this.#page?.authority;
  }

  /**
   * Has somebody else carry, or the page itself where there is no address. The one before is left once the new one is there, and
   * what it carried ends. It fails, and all is as it was, where nobody is there.
   */
  change(url: string | undefined): Promise<void> {
    if (url !== undefined)
      return new Promise((resolve, reject) => {
        this.#reach(url, resolve, () => reject(new Error(`nobody carries to the network at ${url}`)));
      });
    if (!this.#page) return Promise.reject(new Error("the page is not its programs' network: nothing was given for that (`MachineOptions.page')"));
    this.#leave();
    this.#url = undefined;
    clearTimeout(this.#later);
    this.#options.there(this.#page.servers);
    return Promise.resolve();
  }

  /** Asks somebody to carry: `there' once he does, `lost' where he does not. */
  #reach(url: string, there: () => void, lost: () => void): Carrier {
    const carrier: Carrier = new Carrier(url, this, (servers) => {
      if (this.#carrier !== carrier) this.#leave();
      this.#carrier = carrier;
      this.#url = url;
      this.#pause = kSoon;
      this.#isToldGone = false;
      clearTimeout(this.#later);
      this.#kernel.exports.page_network(1);
      this.#options.there(servers);
      there();
    }, () => {
      if (this.#carrier === carrier) this.#lost();
      else lost();
    });
    return carrier;
  }

  /** Nobody carries any more: what was carried ends. */
  #leave() {
    const carrier = this.#carrier;
    if (!carrier) return;
    this.#carrier = undefined;
    carrier.end();
    for (const [number, { exit }] of [...this.#ways])
      if (exit === carrier) {
        this.#ways.delete(number);
        this.#refuse(number);
      }
  }

  // Whoever carried is gone: until he is there again the page does what it can, or nothing is opened. An app that was suspended
  // has lost its sockets, and listens again when it goes on.
  #lost() {
    this.#leave();
    if (!this.#isToldGone) {
      this.#options.gone();
      if (this.#page) this.#options.there(this.#page.servers);
      else this.#kernel.exports.page_network(0);
    }
    this.#isToldGone = true;
    const again = () => void this.#reach(this.#url!, () => {}, () => this.#tryLater(again));
    this.#tryLater(again);
  }

  #tryLater(again: () => void) {
    clearTimeout(this.#later);
    this.#later = setTimeout(again, this.#pause);
    this.#pause = Math.min(this.#pause * 2, kLate);
  }

  /** Who is to have a connection: whom the page gave an address it goes to itself. */
  #exitTo(address: Address): Exit | undefined {
    return this.#page && isOfPage(address.bytes) ? this.#page : this.#carrier ?? this.#page;
  }

  /** The kernel says that a way has something to carry, or to end. */
  stirred(number: number) {
    const state = this.#kernel.exports.page_way(number, this.#address);
    let way = this.#ways.get(number);
    if (state === kOver) return this.#end(number);
    if (!way) {
      if (state !== kOpening && state !== kLetters) return;
      const to = this.#readAddress(), exit = this.#exitTo(to);
      // The kernel let it be asked for before it was told that the carrier is gone: nobody would answer.
      if (!exit) return this.#refuse(number);
      way = { exit, room: kWindow, came: [], finishedOut: false, finishedIn: false };
      this.#ways.set(number, way);
      exit.open(number, state === kLetters ? kDatagram : kStream, to);
    }
    if (state === kOpened) this.#pump(number, way);
    if (state === kLetters)
      for (;;) {
        const size = this.#kernel.exports.page_way_letter(number, this.#buffer, kSome, this.#address);
        if (size < 0) break;
        const to = this.#readAddress(), exit = this.#page && isOfPage(to.bytes) ? this.#page : way.exit;
        exit.letter(number, this.#kernel.bytes(this.#buffer, size), to);
      }
  }

  #pump(number: number, way: Way) {
    const { exports } = this.#kernel;
    while (way.room > 0 && !way.finishedOut) {
      const size = exports.page_way_take(number, this.#buffer, Math.min(kSome, way.room));
      if (size === 0) break;
      if (size < 0) {
        way.finishedOut = true;
        way.exit.finish(number);
        break;
      }
      way.room -= size;
      way.exit.bytes(number, this.#kernel.bytes(this.#buffer, size));
    }
    while (way.came.length) {
      const [bytes] = way.came;
      const some = bytes.subarray(0, kSome);
      this.#kernel.bytes(this.#buffer, some.length).set(some);
      const taken = exports.page_way_give(number, this.#buffer, some.length) >>> 0;
      if (taken) way.exit.room(number, taken);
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
    const way = this.#ways.get(number);
    if (this.#ways.delete(number)) way!.exit.close(number);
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
