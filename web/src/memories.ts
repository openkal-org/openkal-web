// The memories of programs, and what the engine has for them. A shared memory reserves addresses for the largest size it
// may grow to. A desktop's engine gives a range of 4 GiB to each, though to few at a time, and has it back late. WebKit
// on a phone has 16 GiB for all of them together, and had less than 2 GiB before 2024: there each has a part of it.

export class NoMemory extends Error {}

/** WebAssembly's page. Sizes in here are counted in it. */
export const kUnit = 65536;
const kWhole = 65536; // 4 GiB
const kMiB = 16;
const kStep = 128 * kMiB;
const kKernels = 512 * kMiB;
/**
 * Left to the engine, at most, where memories share a range: WebKit has the bytes of every `ArrayBuffer' in the same one, and
 * ends the page's process where it finds no room for what came from the network.
 */
const kEngines = 256 * kMiB;
/** WebKit gives so many memories 4 GiB each, whatever they may grow to. */
const kLargest = 3;
/** What a program may grow to at least, where nothing else is said (`MachineOptions.least'). */
export const kLeast = 384 * kMiB * kUnit;

/**
 * What a program has of what there is: a part of it, though no more than is enough for its kind; of a lot, a smaller part
 * than that, so that more of them have room.
 */
export interface Kind {
  part: number;
  enough: number;
  ofMuch: number;
}
/** A compiler takes 200 MB, its image alone 60. */
export const kLarge: Kind = { part: 1 / 4, enough: 1024 * kMiB, ofMuch: 1 / 6 };
/** The shell that waits for it takes 20. */
export const kSmall: Kind = { part: 1 / 12, enough: 256 * kMiB, ofMuch: 1 / 32 };
/** One that begins another in a moment, as a rule, and that one has a memory of its own. */
export const kPassing: Kind = { part: 0, enough: 0, ofMuch: 0 };

/** For so many ms what others had may be on its way back to the engine. */
const kPatience = 1000;
/** And so many where a program is over whose memory is there again for certain, once it was cleared. */
const kClearing = 10_000;
/** And so many where nothing runs yet: a page that is loaded again, or begins another machine, waits for what the one before had. */
const kFirst = 10_000;

/** From where to where a memory was written to. */
export type Part = [begin: number, end: number];

/**
 * What an engine gives. WebKit collects the garbage of a page where it refuses a memory, and only there: a memory that nobody
 * has any more is its own for as long as buffers alone are refused.
 */
export interface Engine {
  /** One that may grow to `most'. */
  memory(initial: number, most: number): WebAssembly.Memory | undefined;
  /**
   * Addresses that nothing lies at. An engine in which memories share a range takes them from there as it does a memory's, and
   * has them back as soon as they are let go.
   */
  hold(units: number): Held | undefined;
  /** Is asked for more than so much, which is all there is, and refuses; what this thread has as garbage goes. */
  refuse(units: number): void;
}
export interface Held {
  letGo(): void;
}

const kEngine: Engine = {
  memory(initial, most) {
    try {
      return new WebAssembly.Memory({ initial, maximum: most, shared: true });
    } catch {
      return undefined;
    }
  },
  hold(units) {
    try {
      const held = new ArrayBuffer(0, { maxByteLength: units * kUnit });
      return { letGo: () => void held.transferToFixedLength(0) };
    } catch {
      return undefined;
    }
  },
  refuse(units) {
    // What is given after all is garbage at once, and goes as the next is refused.
    this.memory(1, units + kStep);
  },
};

/** Where less is free somebody may have what nobody needs. */
const kLittle = 1024 * kMiB;
/** So much is enough for every program to have the most: nobody has to share. */
const kEnough = 16 * kWhole;

/** What is free at this moment for all memories together, to the next 128 MiB; no more than is enough. */
function thereIs(engine: Engine): number {
  const all: Held[] = [];
  let free = 0;
  for (let units = kWhole; units >= kStep && free < kEnough; ) {
    const one = engine.hold(units);
    if (!one) {
      units /= 2;
      continue;
    }
    all.push(one);
    free += units;
  }
  for (const held of all) held.letGo();
  return free;
}

/**
 * WebKit collects the garbage of a thread where it refuses that thread a memory, and nowhere else by itself. So where little is
 * free more is asked for than there is; and the page does so too, which has of its files what it read and put.
 */
export function collect(engine: Engine = kEngine) {
  const free = thereIs(engine);
  if (free < kLittle) engine.refuse(free);
}

/** What memories may grow to together where so much is free, without what the largest take for nothing. */
function usable(free: number): number {
  return free - Math.min(kLargest, Math.floor(free / kWhole)) * (kWhole - 256 * kMiB);
}

export class Memories {
  /** What all may reserve together; undefined as long as each had as much as it asked for. */
  #total: number | undefined;
  /** What was said that they may reserve. */
  readonly #limit: number;
  readonly #engine: Engine;
  /** The engine's own part of what there is, where memories share a range. */
  #engines = 0;
  #isShared = false;
  readonly #least: number;
  readonly #most = new WeakMap<WebAssembly.Memory, number>();
  readonly #numbers = new WeakMap<WebAssembly.Memory, number>();
  #count = 0;
  #reserved = 0;
  #kernel = 0;
  /** Of those whose program is over, until the next one may have them or the engine has them back. */
  #returning = 0;
  /** Of those, what was neither kept nor dropped yet. */
  #clearing = 0;
  readonly #returned = new FinalizationRegistry<number>((units) => void (this.#returning -= units));
  /** Of programs that ended, as they were when they were made; and how much the engine holds of each by now. */
  readonly #spare: WebAssembly.Memory[] = [];
  readonly #held = new WeakMap<WebAssembly.Memory, number>();
  readonly #holes = new WeakMap<WebAssembly.Memory, Part[]>();
  /** Settled as one is kept for the next program. */
  #kept = Promise.withResolvers<void>();
  #suits: (memory: WebAssembly.Memory) => boolean = () => false;

  /** Told of each that is not used again: the engine has its range back once nobody holds it. */
  readonly #dropped: (memory: WebAssembly.Memory) => void;
  /** Asked to have the page collect its garbage. */
  readonly #short: () => void;

  /**
   * `least' is what a program may grow to at least, in bytes, or it is not begun. `total' is what all may reserve together,
   * where somebody says it; otherwise it is what the engine has free (`thereIs'), if that is not enough for everybody.
   */
  constructor(least: number, total: number | undefined, dropped: (memory: WebAssembly.Memory) => void, short: () => void, engine = kEngine) {
    this.#dropped = dropped;
    this.#short = short;
    this.#engine = engine;
    this.#least = Math.ceil(least / kUnit);
    this.#limit = total === undefined ? Infinity : Math.floor(total / kUnit);
    if (total !== undefined) this.#total = this.#limit;
    else if (thereIs(engine) < kEnough) this.#isShared = true, this.#look();
  }

  /** There may be more than before: what a page had before this one comes back late. */
  #look() {
    if (!this.#isShared) return;
    const free = thereIs(this.#engine);
    this.#engines = Math.max(this.#engines, Math.min(kEngines, Math.ceil(free / 8)));
    this.#total = Math.max(this.#total ?? 0, this.#reserved + usable(free) - this.#engines);
  }

  #collect() {
    collect(this.#engine);
    this.#short();
  }

  /** A new one, where that leaves the engine its part: nobody else takes that while it is held here. */
  #reserve(initial: number, units: number): WebAssembly.Memory | undefined {
    if (!this.#isShared) return this.#engine.memory(initial, units);
    // Asked for in any case: if it is refused, the engine has back what nobody has any more.
    const before = this.#engine.hold(this.#engines), memory = this.#engine.memory(initial, units);
    const engines = before ?? this.#engine.hold(this.#engines);
    engines?.letGo();
    return engines && memory;
  }

  #made(memory: WebAssembly.Memory, units: number): WebAssembly.Memory {
    this.#most.set(memory, units);
    this.#numbers.set(memory, ++this.#count);
    this.#reserved += units;
    return memory;
  }

  /**
   * The kernel's own, of `most' bytes or of a small part of what there is for all. It has its size from the beginning and
   * never grows, which takes nothing of the device until it is written to; but WebKit counts all of it, and gives all
   * memories together three times what the device lets a page have. So it is no more than `kKernels' where that is little.
   * Every worker has an instance over it: WebKit before 2026-11-19 fails where a memory grows as such a worker is ended,
   * and a worker of WebKit's that does not leave the kernel, as the volume's, finds what was added out of its bounds. What a page before this one had, as before a
   * reload, may still be on its way back: it is waited for, and a smaller one is taken where that does not help.
   */
  async kernels(most: number): Promise<WebAssembly.Memory> {
    const wanted = Math.ceil(most / kUnit);
    // Others that had nearly all of it are over, as a rule, and the engine has theirs back once it is made to look.
    if (this.#isShared && thereIs(this.#engine) < kWhole) this.#collect(), this.#look();
    let units = this.#total === undefined ? wanted : Math.min(wanted, kKernels, Math.max(kStep, Math.floor(this.#total / 8)));
    for (const begun = Date.now(); ; await new Promise((resolve) => setTimeout(resolve, 20))) {
      const memory = this.#reserve(units, units);
      if (memory) {
        this.#kernel = units;
        return this.#made(memory, units);
      }
      if (Date.now() - begun < (units > kStep ? kPatience : kFirst)) continue;
      if (units <= kStep) throw new NoMemory("there is no memory for the kernel");
      units = Math.max(kStep, Math.ceil(units / 2));
    }
  }

  /** Tells a memory from the others, in every worker. */
  numberOf(memory: WebAssembly.Memory): number {
    return this.#numbers.get(memory)!;
  }

  /** The largest size a memory may have, in bytes. */
  largest(memory: WebAssembly.Memory): number {
    return this.#most.get(memory)! * kUnit;
  }

  /**
   * One of `end' bytes at least, that may grow to `most' bytes; where all have to share, to what its kind has. The parts
   * are of the whole, so that a memory suits the next program of its kind. A small program has no more than half of what is
   * left, for more are to come; a large one may take all of it. Of those that wait one that `suits' goes first.
   */
  async make(end: number, most: number, kind: Kind, suits: (memory: WebAssembly.Memory) => boolean = () => false): Promise<WebAssembly.Memory> {
    this.#suits = suits;
    const initial = Math.ceil(end / kUnit), wanted = Math.min(kWhole, Math.ceil(most / kUnit));
    if (wanted < initial) throw this.#none(initial);
    const least = Math.min(wanted, Math.max(initial, this.#least));
    const kMoment = 50;
    let isAsked = false;
    // Where a program just ended, or a range is on its way back to the engine, there is one in a moment.
    for (let begun = Date.now(); ; await Promise.race([this.#kept.promise, new Promise((resolve) => setTimeout(resolve, 20))])) {
      this.#look();
      const given = this.#given(wanted, least, kind);
      // One of a large program's is the last that a small one takes: the next large one would find none.
      const enough = kind === kLarge ? given : Math.max(least, Math.ceil(given / 2));
      const memory = this.#again(initial, given, given * 1.5) ?? this.#fresh(initial, given) ??
        this.#again(initial, enough, given) ?? this.#again(initial, given);
      if (memory) return memory;
      const isReturning = this.#returning || (this.#total !== undefined && this.#reserved + given <= this.#limit);
      const waited = Date.now() - begun;
      if (!isAsked && this.#isShared) isAsked = true, this.#collect();
      if (waited <= (this.#clearing ? kClearing : isReturning ? kPatience : kMoment)) continue;
      // The largest there is, then: made anew, or left by another.
      for (let units = given; units > least; ) {
        units = Math.max(least, units - Math.ceil(given / 8));
        const smaller = this.#again(initial, units) ?? this.#fresh(initial, units);
        if (!smaller) continue;
        // One that is smaller than it was to be tells how much there is.
        this.#total ??= this.#reserved;
        return smaller;
      }
      if (this.#total !== undefined && this.#reserved === this.#kernel && waited < kFirst) continue;
      if (!this.#spare.length) {
        // The engine has less than it seemed to have: from now on the parts are of that.
        if (this.#total !== undefined) this.#total = Math.min(this.#total, this.#reserved);
        throw this.#none(least);
      }
      // Those that wait for a program are too small for this one, and in its way.
      for (const spare of this.#spare.splice(0)) {
        this.ending(spare);
        this.drop(spare);
      }
      begun = Date.now();
    }
  }

  #none(units: number): NoMemory {
    const mib = (units: number) => Math.round(units / kMiB);
    return new NoMemory(`there is no memory for the program: it needs ${mib(units)} MiB, ${mib(this.#reserved)} are taken` +
      `${this.#total === undefined ? "" : ` of ${mib(this.#total)}`}, ${mib(this.#returning)} are not back yet`);
  }

  /** What programs may have together, and what of that none has; nothing where each has as much as it asks for. */
  #shared(): { all: number; left: number } | undefined {
    if (this.#total === undefined) return undefined;
    const all = this.#total - this.#kernel;
    const held = this.#spare.reduce((sum, spare) => sum - this.#most.get(spare)!, this.#reserved - this.#kernel);
    return { all, left: Math.max(0, all - held) };
  }
  /** The same in bytes. */
  get shared(): { all: number; left: number } | undefined {
    const shared = this.#shared();
    return shared && { all: shared.all * kUnit, left: shared.left * kUnit };
  }

  /** How far the next one is to grow. */
  #given(wanted: number, least: number, kind: Kind): number {
    const shared = this.#shared();
    if (!shared) return wanted;
    const { all, left } = shared, own = Math.max(Math.min(all * kind.part, kind.enough), all * kind.ofMuch);
    return Math.min(wanted, Math.max(least, Math.floor(Math.min(own, kind === kLarge ? left : left / 2))));
  }

  #fresh(initial: number, units: number): WebAssembly.Memory | undefined {
    const memory = this.#reserved + units <= this.#limit ? this.#reserve(initial, units) : undefined;
    if (!memory) return undefined;
    this.#made(memory, units);
    // There is more than one that was refused before had told.
    if (this.#total !== undefined) this.#total = Math.max(this.#total, this.#reserved);
    return memory;
  }

  /** The smallest that waits and may grow to `units', but not to more than `most'; before it one that suits. */
  #again(initial: number, units: number, most = Infinity): WebAssembly.Memory | undefined {
    this.#spare.sort((one, other) => Number(this.#suits(other)) - Number(this.#suits(one)) || this.#most.get(one)! - this.#most.get(other)!);
    for (let at = 0; at < this.#spare.length; ++at) {
      const memory = this.#spare[at], lacks = initial - memory.buffer.byteLength / kUnit;
      if (this.#most.get(memory)! < units || this.#most.get(memory)! > most) continue;
      try {
        if (lacks > 0) memory.grow(lacks);
        return this.#spare.splice(at, 1)[0];
      } catch {
        // There are not so many bytes now.
      }
    }
    return undefined;
  }

  /** Its program is over, and it will be kept or dropped. */
  ending(memory: WebAssembly.Memory) {
    this.#returning += this.#most.get(memory)!;
    this.#clearing += this.#most.get(memory)!;
  }

  /**
   * Parts that may hold something of a program before, each of which is large. A program can write where it was given
   * nothing, and nobody sees it; and to clear a range that nobody wrote to would take the memory of all of it.
   */
  holes(memory: WebAssembly.Memory): Part[] {
    return this.#holes.get(memory) ?? [];
  }

  /**
   * What is to be cleared before the next program has it, by the parts that were written to. Large ones between them, in which
   * nothing was given out, are left as they are (`holes').
   */
  toClear(memory: WebAssembly.Memory, written: Part[]): Part[] {
    const kHole = 8 * kMiB * kUnit, size = memory.buffer.byteLength, parts: Part[] = [], holes: Part[] = [];
    let at = 0, from = 0;
    for (const [begin, end] of [...written, [size, size] as Part]) {
      if (begin - at >= kHole) {
        if (at > from) parts.push([from, at]);
        holes.push([at, begin]);
        from = begin;
      }
      at = end;
    }
    if (size > from) parts.push([from, size]);
    this.#holes.set(memory, holes);
    return parts;
  }

  /**
   * Takes one back for the next program, once it was cleared; false where it is not kept. `bytes' were written to, which
   * the engine holds. Where all have to share, more are kept: what is dropped comes back to the engine when it pleases.
   */
  keep(memory: WebAssembly.Memory, bytes: number): boolean {
    const isShared = this.#total !== undefined, mostSpare = isShared ? 8 : 4;
    const mostHeld = Math.min(512 * kMiB, isShared ? Math.max(48 * kMiB, this.#total! * kLarge.part) : 48 * kMiB) * kUnit;
    const held = Math.max(bytes, this.#held.get(memory) ?? 0);
    if (this.#spare.length >= mostSpare) return false;
    if (this.#spare.reduce((all, spare) => all + (this.#held.get(spare) ?? 0), held) > mostHeld) return false;
    this.#held.set(memory, held);
    this.#spare.push(memory);
    this.#returning -= this.#most.get(memory)!;
    this.#clearing -= this.#most.get(memory)!;
    this.#kept.resolve();
    this.#kept = Promise.withResolvers<void>();
    return true;
  }

  /** It is not used again, and the engine has its range back when nobody has it any more. */
  drop(memory: WebAssembly.Memory) {
    const units = this.#most.get(memory)!;
    this.#reserved -= units;
    this.#clearing -= units;
    this.#returned.register(memory, units);
    this.#dropped(memory);
  }
}
