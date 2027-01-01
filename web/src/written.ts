// The memory that a program runs code of its own from, openkal.exec: it writes the code there and publishes it. Where the program
// goes to it, okbc makes a module of it (okbc, docs/spec/module.md, "Code that a program writes"; images.ts has the modules come
// to a thread). What is known of a region lies in the program's memory, before it: every thread of the program has it so, and
// so does a copy of the program.
import { kPage, sweeper } from "./sweep.ts";

/** Each region is in parts of the memory that hold nothing else (okbc, M-31), and begins behind what is known of it. */
export const kPart = 262144, kHead = 65536;
const kImages = 32768, kChanges = 108;
/** The first of the regions; each leads to the next. */
const kFirst = 1328;
// What is known of a region. Its number and the flags lie where those of a library do.
const kNumber = 0, kNext = 4, kFlags = 16, kSize = 20, kPublished = 24;
export const kIsCode = 8;

const kInvalid = 1n, kNotSupported = 7n;

/** What the page offers of openkal.exec. */
export const kExecutable = [
  "kal_exec_alloc", "kal_exec_alloc_at", "kal_exec_granularity", "kal_exec_publish", "kal_exec_publish_part", "kal_exec_seal_part",
  "kal_exec_map_part", "kal_exec_free",
] as const;

/** Code of a region as it is: where it lies, and where a thread went to. */
export interface Code {
  at: number;
  bytes: Uint8Array<ArrayBuffer>;
  address: number;
}
/** The code that a module was made of, of that which lies at `at'; `read' is what the module says of it. */
export function codeOf(read: number[], bytes: Uint8Array, at = 0): Uint8Array {
  const parts = Array.from({ length: read.length / 2 }, (_, index) => bytes.subarray(read[2 * index] - at, read[2 * index + 1] - at));
  const all = new Uint8Array(parts.reduce((size, part) => size + part.length, 0));
  parts.reduce((to, part) => (all.set(part, to), to + part.length), 0);
  return all;
}
export const isSame = (one: Uint8Array, other: Uint8Array) => one.length === other.length && one.every((byte, index) => byte === other[index]);

export interface Around {
  memory: WebAssembly.Memory;
  /** One of openkal's functions. */
  call(name: string, ...given: (number | bigint)[]): bigint;
  /** A number that nothing else of the program has. */
  number(): number;
  /** One task at a time changes what there is. */
  alone<Made>(does: () => Made): Made;
}

export class CodeMemory {
  readonly #around: Around;
  /** The functions of openkal.exec, by their names. */
  readonly names: ReadonlyMap<string, Function>;
  constructor(around: Around) {
    this.#around = around;
    const offer = (does: (...given: number[]) => number | bigint) =>
      (...given: bigint[]): bigint => BigInt(does(...given.map((each) => Number(BigInt.asUintN(53, each)))));
    const offered: Record<(typeof kExecutable)[number], Function> = {
      kal_exec_alloc: offer((size) => around.alone(() => this.#take(size))),
      kal_exec_alloc_at: offer(() => 0),
      kal_exec_granularity: offer(() => kPage),
      kal_exec_publish: offer((region, size) => this.#publish(region, 0, size)),
      kal_exec_publish_part: offer((region, offset, size) => this.#publish(region, offset, size)),
      kal_exec_seal_part: offer((region, offset, size) => (this.#region(region, offset + size) ? 0n : kInvalid)),
      kal_exec_map_part: offer(() => kNotSupported),
      kal_exec_free: offer((region) => (around.alone(() => this.#giveBack(region)), 0)),
    };
    // The kernel of a page has none of it: no place keeps its programs from running what they write. What runs is a module.
    const kInterface = 1n << 9n, kAgain = 1n, kAvailable = 2n;
    this.names = new Map<string, Function>([...Object.entries(offered),
      ["kal_props", (of: bigint) => (of === kInterface ? kAvailable | kAgain : around.call("kal_props", of))]]);
  }

  get #words(): Int32Array {
    return new Int32Array(this.#around.memory.buffer, 0, 1024);
  }
  get #view(): DataView {
    return new DataView(this.#around.memory.buffer);
  }
  #get = (at: number): number => this.#view.getUint32(at, true);
  #set = (at: number, value: number) => this.#view.setUint32(at, value, true);

  #take(size: number): number {
    const whole = Math.ceil((kHead + size) / kPart) * kPart, at = size ? Number(this.#around.call("kal_alloc", whole, kPart)) : 0;
    if (!at) return 0;
    sweeper(this.#around.memory).clear(at, at + whole);
    for (const [where, value] of [[kNumber, this.#around.number()], [kNext, this.#get(kFirst)], [kFlags, kIsCode], [kSize, whole]]) this.#set(at + where, value);
    this.#mark(at, this.#get(at + kNumber));
    this.#set(kFirst, at);
    return at + kHead;
  }
  #mark(at: number, number: number) {
    const view = this.#view;
    for (let part = at / kPart; part * kPart < at + this.#get(at + kSize); ++part) view.setUint16(kImages + 2 * part, number, true);
  }
  /** Where what is known of a region lies, whose first byte the program has; 0 where there is none or it is shorter. */
  #region(first: number, size: number): number {
    for (const at of this.#all()) if (at + kHead === first) return size <= this.#get(at + kSize) - kHead ? at : 0;
    return 0;
  }
  * #all(): Generator<number> {
    for (let at = this.#get(kFirst); at; at = this.#get(at + kNext)) yield at;
  }
  #publish(first: number, offset: number, size: number): bigint {
    return this.#around.alone(() => {
      const at = this.#region(first, offset + size);
      if (!at || offset % kPage) return kInvalid;
      // What was made of the code before it was written anew may not be for what lies there now (M-33).
      if (this.#get(at + kPublished)) Atomics.add(this.#words, kChanges / 4, 1);
      this.#set(at + kPublished, 1);
      return 0n;
    });
  }
  #giveBack(first: number) {
    const at = this.#region(first, 0);
    if (!at) return;
    const before = [...this.#all()].find((each) => this.#get(each + kNext) === at);
    this.#set(before === undefined ? kFirst : before + kNext, this.#get(at + kNext));
    this.#mark(at, 0);
    this.#around.call("kal_free", at, this.#get(at + kSize), kPart);
  }

  /** The numbers of the regions, which the images of the process have none of. */
  numbers(): number[] {
    return [...this.#all()].map((at) => this.#get(at + kNumber));
  }
  /** How often code has changed. */
  changes(): number {
    return Atomics.load(this.#words, kChanges / 4);
  }
  /** The number of the memory that an address of published code lies in, and the code as it is. */
  code(address: number): { number: number; code: Code } | undefined {
    for (const at of this.#all()) {
      const size = this.#get(at + kSize), from = at + kHead;
      if (address >= from && address < at + size && this.#get(at + kPublished))
        return { number: this.#get(at + kNumber), code: { at: from, bytes: new Uint8Array(this.#around.memory.buffer, from, size - kHead).slice(), address } };
    }
    return undefined;
  }
}
