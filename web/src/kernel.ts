// The kernel as one worker has it: an instance of its own over the memory all of them share, and the
// port it asks (src/port.cpp).

import type { Images } from "./images.ts";

export interface KernelShare {
  module: WebAssembly.Module;
  memory: WebAssembly.Memory;
}

/** The file the volume is kept in, as the one worker has it that reads and writes it. */
export interface Kept {
  size(): number;
  /** False where there is no room for a longer one. */
  resize(size: number): boolean;
  read(at: number, to: Uint8Array): boolean;
  write(at: number, from: Uint8Array): boolean;
  flush(): boolean;
  close(): void;
}

/** The program a worker runs a task of. */
export interface Guest {
  memory: WebAssembly.Memory;
  enter(address: number, first: bigint, second: bigint, stack: number): bigint;
  /** Makes a call that another worker of the task had no more stack for. */
  resume(call: number): void;
  /** The thread register, as the program last set it. */
  thread(): bigint;
  /**
   * Makes the instance as a new one is, for another task that begins with this thread register; for the first of a program it
   * puts the image in the memory, which was cleared. Not every module has it.
   */
  renew?(isFirst: boolean, thread: bigint): void;
}

/** What the kernel has to say to the page's worker, from whichever worker it is asked in. */
export interface Notices {
  /** A task is to be run, a program begun, or one told that it was asked to end. */
  start(slot: number): void;
  spawn(program: number): void;
  request(program: number): void;
  /** Another worker is to carry a task's calls on, as the so manyth. */
  deeper(slot: number, level: number): void;
  /** A way out of the page has something to carry. */
  outside(way: number): void;
  /** A program is to be begun in a copy of the calling one's memory, with the calling task's thread register. */
  copy(program: number, thread: bigint): void;
  /** Something is asked about a secret. */
  secret(number: number): void;
  /** Something was written, to a terminal or another outlet, and is to be taken. */
  output(): void;
  ended(program: number, status: number, terminated: number): void;
  /** The memory of a program, for the one worker that has them all. */
  memoryOf?(program: number): WebAssembly.Memory | undefined;
}

/** Thrown to leave a program's code: its task has nothing more to run. */
export const kLeft = Symbol("left");

const kUnit = 65536;
const kGrowth = 256; // units: a program's memory grows by 16 MiB or by more

export class Kernel {
  readonly exports: Record<string, any>;
  readonly memory: WebAssembly.Memory;
  #openkal: Map<string, Function> | undefined;
  #guest: Guest | undefined;
  #bytes: Uint8Array;
  #guestBytes = new Uint8Array();

  constructor(share: KernelShare, notices: Notices, kept?: Kept) {
    this.memory = share.memory;
    this.#bytes = new Uint8Array(share.memory.buffer);
    const env: Record<string, WebAssembly.ImportValue> = {
      memory: share.memory,
      emscripten_get_now: () => performance.now(),
      emscripten_resize_heap: (size: number) => this.#grow(size >>> 0),
      _abort_js: () => { throw new Error("the kernel stopped"); },
      __do_set_thread_state: () => {},
      pthread_mutex_lock: () => 0,
      pthread_mutex_unlock: () => 0,
    };
    // A kernel that was built with checks has more ways to stop.
    for (const { module: from, name } of WebAssembly.Module.imports(share.module))
      if (from === "env") env[name] ??= () => { throw new Error(`the kernel stopped: ${name}`); };
    const instance = new WebAssembly.Instance(share.module, {
      host: { ...this.#host(notices), ...this.#store(kept) },
      env,
      wasi_snapshot_preview1: { fd_close: () => 0, fd_write: () => 0, fd_seek: () => 0 },
    });
    this.exports = instance.exports;
  }

  /** openkal's functions by their names, as a program's module imports them. */
  get openkal(): ReadonlyMap<string, Function> {
    if (this.#openkal) return this.#openkal;
    const { page_names, page_name_count, __indirect_function_table: table } = this.exports;
    const count = page_name_count() as number, kWord = 4;
    const at = page_names() >>> 0, words = this.bytes(at, 2 * kWord * count);
    const view = new DataView(words.buffer, words.byteOffset, words.length);
    const nameAt = (address: number) => {
      const kLongest = 64;
      const bytes = this.bytes(address, kLongest);
      return new TextDecoder().decode(bytes.slice(0, bytes.indexOf(0)));
    };
    return this.#openkal = new Map(Array.from({ length: count }, (_, index) => [
      nameAt(view.getUint32(2 * kWord * index, true)),
      table.get(view.getUint32(2 * kWord * index + kWord, true)) as Function,
    ]));
  }

  /** The program whose task this worker runs, or none. */
  set guest(guest: Guest | undefined) {
    this.#guest = guest;
    this.#guestBytes = guest ? new Uint8Array(guest.memory.buffer) : new Uint8Array();
  }

  /** The kernel's memory from an address on, as it is now. */
  bytes(at: number, size: number): Uint8Array {
    if (at + size > this.#bytes.length) this.#bytes = new Uint8Array(this.memory.buffer);
    return this.#bytes.subarray(at, at + size);
  }

  /** Calls with each text or block of bytes put in the kernel's memory, as an address and a size. */
  call(name: string, ...values: (number | string | Uint8Array)[]): number {
    const taken: number[] = [];
    const given: number[] = [];
    for (const value of values) {
      if (typeof value === "number") {
        given.push(value);
        continue;
      }
      const bytes = typeof value === "string" ? new TextEncoder().encode(value) : value;
      const at = this.exports.page_take(Math.max(bytes.length, 1)) >>> 0;
      if (!at) throw new Error("the kernel has no memory left");
      this.bytes(at, bytes.length).set(bytes);
      taken.push(at);
      given.push(at, bytes.length);
    }
    try {
      return this.exports[name](...given);
    } finally {
      for (const at of taken) this.exports.page_give_back(at);
    }
  }

  /** Bytes of the kernel that are given out in parts: `part' puts some at an address and says how many. */
  whole(size: number, part: (offset: number, to: number, size: number) => number): Uint8Array<ArrayBuffer> {
    const bytes = new Uint8Array(size);
    const kSome = 1 << 20;
    const at = this.exports.page_take(kSome) >>> 0;
    if (!at) throw new Error("the kernel has no memory left");
    try {
      for (let done = 0; done < size; ) {
        const now = part(done, at, kSome);
        if (now <= 0) throw new Error("a file became shorter as it was read");
        bytes.set(this.bytes(at, now), done);
        done += now;
      }
      return bytes;
    } finally {
      this.exports.page_give_back(at);
    }
  }

  /** A text the kernel writes where there is room for it, and says the length of. */
  text(write: (to: number, room: number) => number): string {
    const kRoom = 4096;
    const at = this.exports.page_take(kRoom) >>> 0;
    try {
      const size = Math.min(write(at, kRoom) >>> 0, kRoom);
      return new TextDecoder().decode(this.bytes(at, size).slice());
    } finally {
      this.exports.page_give_back(at);
    }
  }

  #grow(size: number): number {
    const units = Math.ceil(size / kUnit) - this.memory.buffer.byteLength / kUnit;
    if (units <= 0) return 1;
    try {
      this.memory.grow(units);
      return 1;
    } catch {
      return 0;
    }
  }

  // The program's bytes at an address, or null where they are not in its memory.
  #at(address: number, size: number): Uint8Array | null {
    if (address + size > this.#guestBytes.length) {
      if (!this.#guest) return null;
      this.#guestBytes = new Uint8Array(this.#guest.memory.buffer);
      if (address + size > this.#guestBytes.length) return null;
    }
    return this.#guestBytes.subarray(address, address + size);
  }

  #store(kept: Kept | undefined) {
    const some = (at: number, size: number) => this.bytes(at >>> 0, size >>> 0);
    return {
      store_size: () => kept?.size() ?? 0,
      store_resize: (size: number) => Number(kept?.resize(size) ?? false),
      store_read: (at: number, to: number, size: number) => Number(kept?.read(at, some(to, size)) ?? false),
      store_write: (at: number, from: number, size: number) => Number(kept?.write(at, some(from, size)) ?? false),
      store_flush: () => Number(kept?.flush() ?? false),
    };
  }

  #host(notices: Notices) {
    const begun = performance.timeOrigin - 1_700_000_000_000;
    return {
      read: (to: number, from: number, size: number): number => {
        const bytes = this.#at(from >>> 0, size >>> 0);
        if (!bytes) return 0;
        this.bytes(to >>> 0, size >>> 0).set(bytes);
        return 1;
      },
      write: (to: number, from: number, size: number): number => {
        const bytes = this.#at(to >>> 0, size >>> 0);
        if (!bytes) return 0;
        bytes.set(this.bytes(from >>> 0, size >>> 0));
        return 1;
      },
      clear: (to: number, size: number): number => {
        const bytes = this.#at(to >>> 0, size >>> 0);
        if (!bytes) return 0;
        bytes.fill(0);
        return 1;
      },
      load: (address: number, value: number): number => {
        const bytes = this.#at(address >>> 0, 4);
        if (!bytes || (address & 3) !== 0) return 0;
        const seen = Atomics.load(new Int32Array(bytes.buffer, bytes.byteOffset, 1), 0);
        new DataView(this.memory.buffer).setInt32(value >>> 0, seen, true);
        return 1;
      },
      reach: (end: number): number => {
        const memory = this.#guest?.memory;
        if (!memory) return 0;
        for (;;) {
          const lacks = Math.ceil(end / kUnit) - memory.buffer.byteLength / kUnit;
          if (lacks <= 0) return 1;
          try {
            memory.grow(Math.max(lacks, kGrowth));
          } catch {
            // The larger step may be past the end where the smaller one is not.
            try {
              memory.grow(lacks);
            } catch {
              return memory.buffer.byteLength >= end ? 1 : 0;
            }
          }
        }
      },
      // Of nearly one clock for every worker, which `performance.now' alone is not; the kernel sees to it
      // that none is behind another. WebKit works the origin out anew each time it is asked for it.
      monotonic: () => (begun + performance.now()) * 1e6,
      wall: () => Date.now() * 1e6,
      granularity: () => ((globalThis as any).crossOriginIsolated === false ? 1_000_000 : 20_000),
      random: (to: number, size: number) => {
        const some = crypto.getRandomValues(new Uint8Array(size >>> 0));
        this.bytes(to >>> 0, size >>> 0).set(some);
      },
      parallelism: () => (globalThis as any).navigator?.hardwareConcurrency ?? 1,
      enter: (address: number, first: bigint, second: bigint, stack: number): bigint =>
        this.#guest!.enter(address >>> 0, first, second, stack >>> 0),
      resume: (call: number) => this.#guest!.resume(call >>> 0),
      deeper: (slot: number, level: number) => notices.deeper(slot, level),
      leave: () => { throw kLeft; },
      start: (slot: number) => notices.start(slot),
      output: () => notices.output(),
      spawn: (program: number) => notices.spawn(program),
      request: (program: number) => notices.request(program),
      outside: (way: number) => notices.outside(way),
      secret: (number: number) => notices.secret(number),
      copy: (program: number) => notices.copy(program, this.#guest!.thread()),
      count: (program: number, address: number) => {
        const memory = notices.memoryOf?.(program);
        if (memory) Atomics.add(new Int32Array(memory.buffer), (address >>> 0) / 4, 1);
      },
      ended: (program: number, status: number, terminated: number) =>
        notices.ended(program, status, terminated),
    };
  }
}

/**
 * The program in a memory, for the worker that is to run it. The first puts the image in the memory, and those of other
 * tasks find it there. `deep' is how deep this worker can go: see room.ts; `isMain' says whether the task it has now is
 * the program's main thread.
 */
export function guestOf(
  module: WebAssembly.Module,
  memory: WebAssembly.Memory,
  images: Images,
  isFirst: boolean,
  deeper: Function,
  deep: number,
  isMain: WebAssembly.Global,
  thread: bigint,
): Guest {
  const room = new WebAssembly.Global({ value: "i32", mutable: true }, deep);
  const shared = { memory, room, main: isMain, deeper: deeper as WebAssembly.ImportValue, reach: images.reach, absent: images.absent };
  const instance = new WebAssembly.Instance(module, { okbc: { ...shared, started: isFirst ? 0 : 1 }, kal: images.given() as Record<string, WebAssembly.ImportValue> });
  // A call that is carried on needs so much in any worker, or it would be handed on again.
  const least = instance.exports["okbc.least"] as WebAssembly.Global | undefined;
  if (least) room.value = Math.max(room.value, least.value);
  const enter = instance.exports["okbc.enter"] as Function;
  const renew = instance.exports["okbc.renew"] as Function | undefined;
  const resume = instance.exports["okbc.continue"] as Function | undefined;
  const register = instance.exports["okbc.thread"] as WebAssembly.Global | undefined;
  // What the loader calls meanwhile runs in the task that asked it.
  images.begun(instance.exports, shared, (address, first, second, stack) =>
    enter(BigInt(address), BigInt(first), BigInt(second), BigInt(stack), register?.value ?? thread));
  let begins = isFirst, isProgram = isFirst;
  return {
    memory,
    enter(address, first, second, stack) {
      if (begins) begins = false, images.begins(stack);
      const given = enter(BigInt(address), first, second, BigInt(stack), thread);
      images.returned(isProgram, address, given, stack);
      return given;
    },
    thread: () => register?.value ?? 0n,
    resume: (call) => resume!(BigInt(call)),
    renew: renew && ((isFirst, next) => {
      thread = next;
      begins = isProgram = isFirst;
      renew(Number(isFirst));
    }),
  };
}
