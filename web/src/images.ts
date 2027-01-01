// The images of a program: what its loader offers it by the names `oki_...' (openkal-image, docs/images.md), which `dlopen'
// is made of. The program is one module, and a library that it opens is another, translated by itself and placed in the
// program's memory (okbc, docs/spec/module.md, "A library that is opened"). What the loader knows lies in that memory too: so
// every thread of the program knows it, and so does a copy of the program.
import { namesFor, type Bound, type Image } from "./image.ts";
import { sweeper } from "./sweep.ts";
import { CodeMemory, codeOf, isSame, kIsCode, type Code } from "./written.ts";

/** A library that was translated: the same for every program, by the SHA-256 of the image. */
export interface Library {
  digest: string;
  module: WebAssembly.Module;
  image: Image;
  names?: Names;
}
/** Code that the program wrote, as this thread has it: what it was made of, and as of which changes that was so. */
interface Translation {
  image: Image;
  code: Uint8Array;
  since: WebAssembly.Global;
  arrive: Function;
}
/** What others may bind to: `name@version' beside the name where it has a version. */
interface Names {
  names: Record<string, number>;
  weak: string[];
}

/** What is asked for: the image a file holds, or one that the program opened before, by its digest. */
export type Asked = { key: string; name: string; bytes: Uint8Array<ArrayBuffer> } | { digest: string };

/** What the worker has for it. */
export interface Worker {
  /** Those this worker has, by their digests, and the digests by what tells a file as it is from any other. */
  libraries: Map<string, Library>;
  digests: Map<string, string>;
  /** Waits until there is a module; says why where there is none. */
  bring(asked: Asked): Library | string;
  /** The same of code that the program wrote, or the module of none; nothing where nobody translates it. */
  translate?(code?: Code): Pick<Library, "module" | "image"> | string;
  /** One of openkal's functions. */
  call(name: string, ...given: (number | bigint)[]): bigint;
  /** What the program was started as, and the task that runs here. */
  startedAs(): string;
  task(): number;
}

/** What the loader offers. */
export const kLoader = [
  "oki_open", "oki_open_bytes", "oki_start", "oki_hold", "oki_close", "oki_at_end", "oki_exit", "oki_symbol", "oki_find", "oki_needed",
  "oki_containing", "oki_name", "oki_base", "oki_each",
] as const;
type Offered = (typeof kLoader)[number];

// Of the first 65536 bytes, 1024 to 32767 are the runner's: words of 32 bits, then texts.
const kLock = 1024, kDepth = 1028, kWalks = 1032, kCame = 1036, kGone = 1040, kFirst = 1044, kLast = 1048, kLeft = 1052, kProgramEnds = 1056,
  kEnds = 1060, kMostEnds = 64, kName = 2048, kMostName = 4096;
/** Where the numbers of the images lie, and how much of the memory each is for (M-25). */
const kImages = 32768, kPart = 262144;

// A library's own first 65536 bytes: what is known of it.
const kNumber = 0, kNext = 4, kBefore = 8, kHolders = 12, kFlags = 16, kSize = 20, kNeeds = 24, kUses = 28, kOver = 32, kLeftBefore = 36, kDigest = 64,
  kUsed = 128, kOwnName = 32768;
const kMostUsed = (kOwnName - kUsed) / 4, kHead = 65536;
const kStarted = 1, kOffered = 2, kHasLeft = 4; // its flags

const kStopped = 1, kGlobal = 2, kHeld = 4; // the flags of `oki_open'
const kIsProgram = 1;
const kArchitecture = "aarch64";

class Refused extends Error {}

/** A copy of a program has the one thread that asked for it: what the others had taken is free. */
export function copied(memory: WebAssembly.Memory) {
  new Int32Array(memory.buffer, kLock, 3).fill(0);
}

const words = new TextDecoder(), toBytes = new TextEncoder();

/** An image as it lies in the memory: what its ELF header leads to, and nothing of one without. */
class Headers {
  readonly at: number = 0;
  readonly count: number = 0;
  readonly #view: DataView;
  readonly #base: number;
  readonly #dynamic: number | undefined;
  constructor(view: DataView, base: number) {
    this.#view = view;
    this.#base = base;
    const kElf = 0x464c457f;
    if (view.getUint32(base, true) !== kElf) return;
    this.at = base + this.#word(base + 32);
    this.count = view.getUint16(base + 56, true);
    const kSegment = 56, kDynamic = 2;
    for (let index = 0; index < this.count; ++index)
      if (view.getUint32(this.at + index * kSegment, true) === kDynamic) this.#dynamic = base + this.#word(this.at + index * kSegment + 16);
  }
  #word(at: number): number {
    return Number(this.#view.getBigUint64(at, true));
  }
  /** The values of a tag of the dynamic section. */
  values(tag: number): number[] {
    const all: number[] = [];
    if (this.#dynamic === undefined) return all;
    for (let at = this.#dynamic; this.#word(at); at += 16) if (this.#word(at) === tag) all.push(this.#word(at + 8));
    return all;
  }
  /** The functions of an array: where it lies, and how many they are. */
  functions(array: number, size: number): { at: number; count: number } {
    const [at] = this.values(array), [bytes] = this.values(size);
    return at && bytes ? { at: this.#base + at, count: bytes / 8 } : { at: 0, count: 0 };
  }
  /** Where the names of a tag are. */
  names(tag: number): number[] {
    const [strings] = this.values(5);
    return this.values(tag).map((at) => this.#base + strings + at);
  }
}
const kNeeded = 1, kSharedName = 14, kBegins = [25, 27] as const, kFinishes = [26, 28] as const;

/** One image of the process, as the loader goes through them. `handle' is where its ELF header lies, and what it is known by. */
interface Found {
  handle: number;
  /** Where the library is placed; of the program, and what it was made with, nothing. */
  at?: number;
  library?: Library;
}

export class Images {
  /** openkal's functions and the loader's, by their names, as a module is given them. */
  readonly names: ReadonlyMap<string, Function>;
  readonly #memory: WebAssembly.Memory;
  readonly #program: Library;
  readonly #worker: Worker;
  readonly #lenient: boolean;
  /** What a library is given of the program's instance. */
  #shared!: WebAssembly.ModuleImports;
  /** The libraries that are being placed: each waits for those it needs. */
  readonly #placing = new Set<string>();
  /** The numbers of those this thread has an instance of. */
  readonly #reached = new Set<number>();
  readonly #code: CodeMemory;
  /** What was made of the code that this thread went to, by the number of its memory. */
  readonly #translations = new Map<number, Translation[]>();
  #enter!: (address: number, first: number, second: number, stack: number) => bigint;

  constructor(openkal: ReadonlyMap<string, Function>, program: Pick<Library, "module" | "image">, memory: WebAssembly.Memory, lenient: boolean, worker: Worker) {
    this.#memory = memory;
    this.#program = { digest: "", ...program };
    this.#lenient = lenient;
    this.#worker = worker;
    this.#code = new CodeMemory({ memory, call: worker.call, number: () => this.#number(), alone: (does) => this.#alone(does) });
    const offered = this.#offered();
    const starts = (["kal_task_start", "kal_task_start_sized"] as const).filter((name) => openkal.has(name));
    this.names = new Map([
      ...openkal, ...(worker.translate ? this.#code.names : []), ...kLoader.map((name) => [name, offered[name]] as const), ...starts.map((name) => [name, this.#starts(openkal.get(name)!)] as const),
    ]);
  }

  /** The names a module imports: of the program, and of a library. */
  given({ module, image }: Pick<Library, "module" | "image"> = this.#program): Record<string, Function> {
    return namesFor(module, image, this.names, this.#lenient);
  }

  /** The program has an instance here. */
  begun(exports: WebAssembly.Exports, shared: WebAssembly.ModuleImports,
        enter: (address: number, first: number, second: number, stack: number) => bigint) {
    this.#enter = enter;
    this.#shared = { ...shared, images: exports["okbc.images"], leave: exports["okbc.leave"], copy: exports["okbc.copy"] };
  }
  /** Before anything of a program runs: what it needs and was not made with is opened, and its names are bound. */
  begins(stack: number) {
    const { image } = this.#program, { needed = [], bound = [] } = image;
    if (!needed.length && !bound.length) return;
    this.#alone(() => {
      const needs = needed.map((name) => this.#needed(name, []));
      const view = this.#view();
      for (const each of bound) {
        const address = this.#bind(each, this.#program, needs);
        for (const word of each.at) view.setBigUint64(word, view.getBigUint64(word, true) + BigInt(address), true);
      }
      for (const each of needs) this.#start(each, stack);
    });
  }
  /** Its instance is another program's from now on: the libraries of the one before are gone. */
  renewed() {
    for (const number of this.#reached) (this.#shared.images as WebAssembly.Table).set(number, null);
    this.#reached.clear();
    this.#translations.clear();
  }

  /** Makes the instance of a library that this thread calls for the first time (M-26). */
  reach = (number: number) => {
    for (const { at, library } of this.#opened()) {
      if (this.#get(at + kNumber) !== number) continue;
      const found = library ?? this.#brought({ digest: this.#digestAt(at) });
      return void this.#instance(found, at, number, false);
    }
    // Code that the program wrote: a module that has no function asks for the one that is called.
    if (this.#code.numbers().includes(number)) return void this.#instance(this.#translated(), 0, number, false);
    throw new WebAssembly.RuntimeError("a call to where no function is");
  };
  /** Has the code that the program wrote at an address in place of what this thread has of that memory (M-32). */
  absent = (address: bigint) => {
    const changes = this.#code.changes(), there = this.#code.code(Number(address));
    if (!there) throw new WebAssembly.RuntimeError("a call to where no function is published");
    const { number, code } = there, all = this.#translations.get(number) ?? [];
    const holds = ({ image, code: of }: Translation) => isSame(of, codeOf(image.read!, code.bytes, code.at));
    let made = all.find((each) => each.image.written!.includes(code.address));
    if (!made || !holds(made)) {
      const found = this.#translated(code), since = new WebAssembly.Global({ value: "i32", mutable: true }, 0);
      const arrive = this.#instance(found, 0, number, false, since);
      const before = made;
      made = { ...found, since, arrive, code: codeOf(found.image.read!, code.bytes, code.at) };
      this.#translations.set(number, [...all.filter((each) => each !== before), made]);
    }
    made.since.value = changes;
    (this.#shared.images as WebAssembly.Table).set(number, made.arrive);
  };
  #translated(code?: Code): Pick<Library, "module" | "image"> {
    const made = this.#worker.translate!(code);
    if (typeof made === "string") throw new WebAssembly.RuntimeError(made);
    return made;
  }

  #instance(library: Pick<Library, "module" | "image">, at: number, number: number, isFirst: boolean, since = new WebAssembly.Global({ value: "i32", mutable: true }, 0)) {
    const { exports } = new WebAssembly.Instance(library.module, {
      okbc: { ...this.#shared, since, started: isFirst ? 0 : 1, at: BigInt(at) as unknown as WebAssembly.ImportValue },
      kal: { ...this.given(library), oki_close: this.#closes(at) } as Record<string, WebAssembly.ImportValue>,
    });
    const images = this.#shared.images as WebAssembly.Table, room = this.#shared.room as WebAssembly.Global;
    room.value = Math.max(room.value, (exports["okbc.least"] as WebAssembly.Global).value);
    if (images.length <= number) images.grow(Math.max(number + 1 - images.length, 16));
    images.set(number, exports["okbc.arrive"]);
    this.#reached.add(number);
    const there = this.#numbers();
    for (const gone of this.#reached) if (!there.has(gone)) images.set(gone, null), this.#reached.delete(gone), this.#translations.delete(gone);
    return exports["okbc.arrive"] as Function;
  }
  /** Those of the images that lie in the memory, also of the ones that have left the process and are not taken down yet. */
  #numbers(): Set<number> {
    const numbers = new Set([...this.#opened()].map(({ at }) => this.#get(at + kNumber)).concat(this.#code.numbers()));
    for (let at = this.#get(kLeft); at; at = this.#get(at + kLeftBefore)) numbers.add(this.#get(at + kNumber));
    return numbers;
  }
  /** One that no other has. They are given in turn, so one that was had before is had again after all the others. */
  #number(): number {
    const kMost = 65535, numbers = this.#numbers();
    if (numbers.size >= kMost) throw new Refused("the process has as many images as can be told apart");
    for (;;) {
      const number = (this.#add(kCame, 1) - 1) % kMost + 1;
      if (!numbers.has(number)) return number;
    }
  }

  // ---- what lies in the memory ----

  #view(): DataView {
    return new DataView(this.#memory.buffer);
  }
  #get(at: number): number {
    return this.#view().getUint32(at, true);
  }
  #set(at: number, value: number) {
    this.#view().setUint32(at, value, true);
  }
  #add(at: number, by: number): number {
    const value = this.#get(at) + by;
    this.#set(at, value);
    return value;
  }
  /** Adds to a word that is changed by who does not have the lock too, and gives what it was. */
  #count(at: number, by: number): number {
    return Atomics.add(new Int32Array(this.#memory.buffer, at, 1), 0, by);
  }
  #text(at: number, most = 65536): string {
    const bytes = new Uint8Array(this.#memory.buffer, at, Math.min(most, this.#memory.buffer.byteLength - at));
    const end = bytes.indexOf(0);
    return words.decode(bytes.slice(0, end < 0 ? undefined : end));
  }
  #put(at: number, text: string, room: number) {
    if (!at || !room) return;
    const bytes = toBytes.encode(text).subarray(0, room - 1), to = new Uint8Array(this.#memory.buffer, at, bytes.length + 1);
    to.set(bytes);
    to[bytes.length] = 0;
  }
  #digestAt(at: number): string {
    return words.decode(new Uint8Array(this.#memory.buffer, at + kDigest, 64).slice());
  }
  #own(at: number): Found & { at: number; library?: Library } {
    return { handle: at + kHead, at, library: this.#worker.libraries.get(this.#digestAt(at)) };
  }

  /** One task at a time opens, starts or ends an image; it may do so again meanwhile. */
  #alone<Made>(does: () => Made): Made {
    const all = new Int32Array(this.#memory.buffer, 0, 1024), lock = kLock / 4, me = this.#worker.task() + 1;
    if (Atomics.load(all, lock) !== me)
      for (let taken; (taken = Atomics.compareExchange(all, lock, 0, me)); ) Atomics.wait(all, lock, taken);
    this.#add(kDepth, 1);
    try {
      return does();
    } finally {
      if (!this.#add(kDepth, -1)) {
        Atomics.store(all, lock, 0);
        Atomics.notify(all, lock, 1);
      }
    }
  }

  // ---- the images there are ----

  /** The program, and the libraries it was made with. */
  #made(): Found[] {
    const { base, libraries = [] } = this.#program.image;
    return [{ handle: base }, ...libraries.map(({ at }) => ({ handle: at }))];
  }
  /** Those that were opened. None is taken out of the memory while anybody goes through them. */
  * #opened(): Generator<Found & { at: number }> {
    this.#count(kWalks, 1);
    try {
      for (let at = this.#get(kFirst), next; at; at = next) {
        next = this.#get(at + kNext);
        yield this.#own(at);
      }
    } finally {
      this.#count(kWalks, -1);
    }
  }
  #all(): Found[] {
    return [...this.#made(), ...this.#opened()];
  }
  #containing(address: number): Found | undefined {
    const { base, end } = this.#program.image;
    if (address >= base && address < end) return this.#made().findLast(({ handle }) => handle <= address);
    if (address >= this.#memory.buffer.byteLength) return undefined;
    const view = this.#view(), numberOf = (part: number) => view.getUint16(kImages + 2 * part, true);
    let part = Math.floor(address / kPart);
    const number = numberOf(part);
    if (!number) return undefined;
    while (numberOf(part - 1) === number) --part;
    return this.#get(part * kPart + kFlags) & (kHasLeft | kIsCode) ? undefined : this.#own(part * kPart);
  }
  #found(handle: number): Found {
    return this.#made().find((each) => each.handle === (handle || this.#program.image.base)) ?? this.#own(handle - kHead);
  }

  #namesOf(library: Library): Names {
    if (library.names) return library.names;
    const [section] = WebAssembly.Module.customSections(library.module, "okbc.names");
    return library.names = section ? JSON.parse(words.decode(section)) : { names: {}, weak: [] };
  }
  #ofOpened(at: number, library?: Library): Library {
    return library ?? this.#brought({ digest: this.#digestAt(at) });
  }
  /** What an image itself has under a name, or 0. */
  #symbol({ handle, at, library }: Found, name: string): number {
    if (at !== undefined) return at + (this.#namesOf(this.#ofOpened(at, library)).names[name] ?? -at);
    const address = this.#namesOf(this.#program).names[name];
    return address !== undefined && this.#containing(address)?.handle === handle ? address : 0;
  }
  #offers(): Found[] {
    return [...this.#opened()].filter(({ at }) => this.#get(at + kFlags) & kOffered);
  }
  /** The same of an image and of what it needs, the nearest first; of none, of the program and of what was opened for everybody. */
  #find(image: Found | undefined, name: string): number {
    if (image?.at === undefined) {
      const own = this.#namesOf(this.#program).names[name];
      if (own !== undefined) return own;
    }
    const program = { handle: this.#program.image.base };
    const seen = new Set<number>(), next = image ? [image] : [...this.#needs(program), ...this.#offers()];
    for (const each of next) {
      if (seen.has(each.handle)) continue;
      seen.add(each.handle);
      const address = this.#symbol(each, name);
      if (address) return address;
      next.push(...this.#needs(each));
    }
    return 0;
  }
  #needs(image: Found): Found[] {
    if (image.at === undefined)
      return new Headers(this.#view(), image.handle).names(kNeeded).flatMap((name) => this.#called(this.#text(name)) ?? []);
    return Array.from({ length: this.#get(image.at + kNeeds) }, (_, index) => this.#found(this.#get(image.at! + kUsed + index * 4)));
  }

  // ---- files ----

  /** The directory the program was given that a name is in, and the name from there; one that begins nowhere is in the working directory. */
  #path(name: string): { directory: bigint; rest: string } | undefined {
    const { call } = this.#worker, kRoom = kMostName - 16, count = Number(call("kal_fs_preopen_count")), isRelative = !name.startsWith("/");
    let best: { directory: bigint; rest: string; length: number } | undefined;
    for (let index = 0; index < count; ++index) {
      if (call("kal_fs_preopen", index, kName, kName + 16, kRoom, kName + 8)) continue;
      const view = this.#view(), size = Number(view.getBigUint64(kName + 8, true));
      if (isRelative) return { directory: view.getBigUint64(kName, true), rest: name };
      const own = words.decode(new Uint8Array(this.#memory.buffer, kName + 16, Math.min(size, kRoom)).slice()), under = own.endsWith("/") ? own : `${own}/`;
      if (name.startsWith(under) && under.length > (best?.length ?? 0))
        best = { directory: view.getBigUint64(kName, true), rest: name.slice(under.length), length: under.length };
    }
    return best;
  }

  /** The image a file holds; nothing where there is no such file. */
  #file(name: string): Library | undefined {
    const { call } = this.#worker, from = this.#path(name);
    if (!from) return undefined;
    const rest = toBytes.encode(from.rest), kRead = 1, kInfo = 64, kFile = 1;
    if (rest.length > kMostName - 16) return undefined;
    new Uint8Array(this.#memory.buffer).set(rest, kName + 16);
    if (call("kal_fs_open", from.directory, kName + 16, rest.length, kRead, kName)) return undefined;
    const file = this.#view().getBigUint64(kName, true);
    try {
      this.#set(kName, kInfo);
      const kWanted = 0x17; // the kind, the length, the time it was modified, the identity
      if (call("kal_fs_file_info", file, kWanted, kName)) throw new Refused(`${name}: what it is cannot be told`);
      const view = this.#view(), size = Number(view.getBigUint64(kName + 8, true));
      if (view.getInt32(kName + 40, true) !== kFile) return undefined;
      const key = [24, 32, 16, 8].map((at) => view.getBigUint64(kName + at, true)).join(" ");
      const known = this.#worker.libraries.get(this.#worker.digests.get(key) ?? "");
      if (known) return known;
      const at = Number(call("kal_alloc", size || 1, 16));
      if (!at) throw new Refused(`${name}: there is no memory to read it`);
      try {
        for (let done = 0; done < size; ) {
          const some = Number(call("kal_fs_read_at", file, at + done, size - done, done));
          if (some <= 0) throw new Refused(`${name}: it cannot be read`);
          done += some;
        }
        return this.#brought({ key, name, bytes: new Uint8Array(this.#memory.buffer).slice(at, at + size) });
      } finally {
        call("kal_free", at, size || 1, 16);
      }
    } finally {
      const kOfFile = 3;
      call("kal_close", kOfFile, file);
    }
  }

  #brought(asked: Asked): Library {
    const library = "digest" in asked ? this.#worker.libraries.get(asked.digest) ?? this.#worker.bring(asked) : this.#worker.bring(asked);
    if (typeof library === "string") throw new Refused(library);
    return library;
  }

  /** Where an image that is asked for by a name alone may lie. */
  #places(name: string, beside: string[]): string[] {
    const { call } = this.#worker, variable = toBytes.encode("OKRUN_PATH"), kRoom = kMostName - 16;
    new Uint8Array(this.#memory.buffer).set(variable, kName);
    const size = Number(call("kal_env_var", kName, variable.length, kName + 16, kRoom));
    const more = size > 0 && size <= kRoom ? words.decode(new Uint8Array(this.#memory.buffer, kName + 16, size).slice()).split(":") : [];
    const own = this.#worker.startedAs();
    const besides = [...beside, own].filter((path) => path.includes("/")).map((path) => path.slice(0, path.lastIndexOf("/")));
    return [...besides.flatMap((directory) => [directory, `${directory}/lib/${kArchitecture}`, `${directory}/lib`]), ...more.filter(Boolean)]
      .map((directory) => `${directory}/${name}`);
  }

  // ---- opening ----

  /** One of the process by the name others need it by. */
  #called(name: string): Found | undefined {
    const merged = this.#program.image.libraries?.find((library) => library.name === name);
    if (merged) return { handle: merged.at };
    return [...this.#opened()].find(({ at, library }) => this.#ofOpened(at, library).image.library === name);
  }

  #open(name: string, flags: number, beside: string[] = [], given?: Uint8Array<ArrayBuffer>): Found {
    if (flags & ~(kStopped | kGlobal | kHeld)) throw new Refused("a flag this loader does not know");
    const isPath = name.includes("/");
    if (!isPath && !given) {
      const there = this.#called(name);
      if (there) return this.#hold(there);
    }
    let library: Library | undefined, path = name;
    if (given) library = this.#brought({ key: "", name, bytes: given });
    else for (path of isPath ? [name] : this.#places(name, beside)) if ((library = this.#file(path))) break;
    if (!library && flags & kHeld) throw new Refused(`the process holds no image ${name}`);
    if (!library) throw new Refused(isPath ? `${name} cannot be opened` : `${name} is not beside the program, in its lib/${kArchitecture} or lib, or along OKRUN_PATH`);
    if (library.image.library === undefined) throw new Refused(`${path}: it is a program and no library`);
    const merged = this.#program.image.libraries?.find(({ sha256 }) => sha256 === library.digest);
    const same = merged ? { handle: merged.at } : [...this.#opened()].find(({ at }) => this.#digestAt(at) === library.digest);
    if (same) return this.#hold(same);
    if (flags & kHeld) throw new Refused(`the process holds no image ${path}`);
    if (this.#placing.has(library.digest)) throw new Refused(`${path}: it needs itself, through what it needs`);
    this.#placing.add(library.digest);
    try {
      return this.#place(library, path);
    } finally {
      this.#placing.delete(library.digest);
    }
  }
  #needed(name: string, beside: string[]): Found {
    try {
      return this.#open(name, kStopped, beside);
    } catch (error) {
      if (error instanceof Refused) error.message = `${beside[0] ?? this.#worker.startedAs()} needs ${name}: ${error.message}`;
      throw error;
    }
  }
  #hold(image: Found): Found {
    if (image.at !== undefined) this.#count(image.at + kHolders, 1);
    return image;
  }

  #place(library: Library, path: string): Found {
    const { image } = library, { call } = this.#worker, size = Math.ceil(image.end / kPart) * kPart;
    const uses: Found[] = [];
    let at = 0;
    try {
      this.given(library);
    } catch (error) {
      throw new Refused(`${path}: ${(error as Error).message}`);
    }
    try {
      for (const name of image.needed ?? []) uses.push(this.#needed(name, [path]));
      const needs = uses.length;
      // Where each name is, before anything is changed.
      const bound = (image.bound ?? []).map((each) => {
        const address = this.#bind(each, library, uses.slice(0, needs), path);
        const from = address ? this.#containing(address) : undefined;
        if (from?.at !== undefined && !uses.some(({ handle }) => handle === from.handle)) uses.push(this.#hold(from));
        return { address, each };
      });
      if (uses.length > kMostUsed) throw new Refused(`${path}: it needs more images than can be told`);
      at = Number(call("kal_alloc", size, kPart));
      if (!at) throw new Refused(`${path}: there is no memory for it`);
      sweeper(this.#memory).clear(at, at + size);

      const number = this.#number(), before = this.#get(kLast);
      for (const [where, value] of [[kNumber, number], [kBefore, before], [kHolders, 1], [kSize, size], [kNeeds, needs], [kUses, uses.length]])
        this.#set(at + where, value);
      uses.forEach(({ handle }, index) => this.#set(at + kUsed + index * 4, handle));
      new Uint8Array(this.#memory.buffer).set(toBytes.encode(library.digest), at + kDigest);
      this.#put(at + kOwnName, path, kMostName);
      this.#instance(library, at, number, true);

      // What the library says of itself is counted from where it lies (M-24).
      const view = this.#view(), add = (word: number, by: number) => view.setBigUint64(at + word, view.getBigUint64(at + word, true) + BigInt(by), true);
      const [moved] = WebAssembly.Module.customSections(library.module, "okbc.moved"), all = new DataView(moved);
      for (let index = 0; index < all.byteLength; index += 4) add(all.getUint32(index, true), at);
      for (const { address, each } of bound) for (const word of each.at) add(word, address || (each.own !== undefined ? at + each.own : 0));
      for (const { name, at: holds } of image.weak) if (!this.names.has(name)) for (const word of holds) view.setBigUint64(at + word, 0n, true);
      for (let part = at / kPart; part * kPart < at + size; ++part) view.setUint16(kImages + 2 * part, number, true);
    } catch (error) {
      if (at) call("kal_free", at, size, kPart);
      for (const use of uses) this.#letGo(use);
      throw error;
    }
    const last = this.#get(kLast);
    this.#set(last ? last + kNext : kFirst, at);
    this.#set(kLast, at);
    return { handle: at + kHead, at, library };
  }

  /**
   * The definition a name of an image is bound to: of what it needs, of the program, of what was opened for everybody. 0 where it has
   * its own, or does without.
   */
  #bind({ name, weak, version, own }: Bound, { image }: Library, needed: Found[], path = this.#worker.startedAs()): number {
    const { names, weak: gives } = this.#namesOf(this.#program), programs = gives.includes(name) ? 0 : names[name] ?? 0;
    if (own !== undefined) return programs;
    const sought = version ? `${name}@${version}` : name;
    for (const each of needed) {
      const address = this.#find(each, sought);
      if (address) return programs && this.#isWeak(address, name) ? programs : address;
    }
    const address = this.#find(undefined, sought);
    if (address || !version) {
      if (!address && !weak) throw new Refused(`${path}: no image of the process has ${name}`);
      return address;
    }
    // One whose names have no versions is taken at its word.
    const plain = this.#find(undefined, name) || needed.reduce((found, each) => found || this.#find(each, name), 0);
    const from = plain ? this.#containing(plain) : undefined;
    if (from && !this.#versions(from).length) return plain;
    const [there] = needed.filter((each) => this.#versions(each).length), has = there && this.#versions(there).at(-1);
    const which = image.needed?.[needed.indexOf(there)] ?? "an image";
    throw new Refused(`${path}: it needs ${version} of ${which}, and the one found provides ${has ? `up to ${has}` : "none"}`);
  }
  /** Whether the image that has a name there has it weakly: then the program's serves everybody (openkal-image, docs/images.md). */
  #isWeak(address: number, name: string): boolean {
    const from = this.#containing(address);
    return !!from && this.#namesIn(from).weak.includes(name);
  }
  #namesIn({ at, library }: Found): Names {
    return this.#namesOf(at !== undefined ? this.#ofOpened(at, library) : this.#program);
  }
  #versions(image: Found): string[] {
    const { names } = this.#namesIn(image);
    return [...new Set(Object.keys(names).flatMap((name) => name.split("@")[1] ?? []))].sort((one, other) => one.localeCompare(other, "en", { numeric: true }));
  }

  // ---- running what an image has before and after ----

  /** Calls each function of an array on the stack of whoever asked; the last first where they finish. `done': where it is kept how many were. */
  #run(handle: number, array: number, size: number, stack: number, done?: number) {
    const { at, count } = new Headers(this.#view(), handle).functions(array, size);
    for (let index = done === undefined ? 0 : this.#get(done); index < count; ++index) {
      if (done !== undefined) this.#set(done, index + 1);
      const address = Number(this.#view().getBigUint64(at + (done === undefined ? index : count - 1 - index) * 8, true));
      if (address) this.#enter(address, 0, 0, beneath(stack));
    }
  }
  #start(image: Found, stack: number) {
    if (image.at === undefined || this.#get(image.at + kFlags) & kStarted) return;
    this.#add(image.at + kFlags, kStarted);
    for (const each of this.#needs(image)) this.#start(each, stack);
    this.#run(image.handle, ...kBegins, stack);
  }

  #letGo({ at }: Found) {
    if (at !== undefined) this.#count(at + kHolders, -1);
  }
  /** One holder of several goes without waiting for whoever opens or ends one. */
  #isHeldStill({ at }: Found): boolean {
    if (at === undefined) return true;
    const holders = new Int32Array(this.#memory.buffer, at + kHolders, 1);
    for (let count = Atomics.load(holders, 0), seen; count > 1; count = seen)
      if ((seen = Atomics.compareExchange(holders, 0, count, count - 1)) === count) return true;
    return false;
  }
  #close(image: Found, stack: number) {
    if (this.#isHeldStill(image)) return;
    this.#alone(() => {
      this.#free();
      this.#letGo(image);
      this.#release(stack);
    });
  }
  /**
   * `oki_close' as an image is given it. Who closes the image it runs in is returned to, so that one ends with the next that is
   * opened or closed, or with the program.
   */
  #closes(from?: number) {
    return (...[image, , , , , , , , stack]: bigint[]): bigint => {
      if (!image) return 0n;
      const found = this.#found(Number(image));
      if (found.at !== undefined && found.at === from) this.#letGo(found);
      else this.#close(found, Number(stack));
      return 0n;
    };
  }
  /** A task holds the image of the function it is started with, until it has returned from it. */
  #starts(start: Function) {
    return (...given: bigint[]): bigint => {
      const image = this.#containing(Number(given[0]));
      if (image) this.#hold(image);
      const answer: bigint = start(...given);
      if (image && BigInt.asIntN(32, answer)) this.#letGo(image);
      return answer;
    };
  }
  /** Ends the images nobody holds: what they have to do last, and then they leave the process. */
  #release(stack: number) {
    for (let found; (found = [...this.#opened()].findLast(({ at }) => !this.#get(at + kHolders))); ) {
      const { at, handle } = found;
      this.#hold(found); // it is closed once, whatever its finalisers do
      if (this.#get(at + kFlags) & kStarted) this.#run(handle, ...kFinishes, stack, at + kOver);
      const next = this.#get(at + kNext), before = this.#get(at + kBefore);
      this.#set(before ? before + kNext : kFirst, next);
      if (next) this.#set(next + kBefore, before);
      else this.#set(kLast, before);
      for (let index = this.#get(at + kUses); index-- > 0; ) this.#letGo(this.#found(this.#get(at + kUsed + index * 4)));
      this.#add(kGone, 1);
      this.#set(at + kFlags, this.#get(at + kFlags) | kHasLeft);
      this.#forgetEnds(at);
      // Its memory stays until the next is opened or closed: the call that closed it may be its own. Who walks over the images
      // finds the next one from it still.
      this.#set(at + kLeftBefore, this.#get(kLeft));
      this.#set(kLeft, at);
    }
  }
  #free() {
    if (this.#get(kWalks)) return;
    for (let at; (at = this.#get(kLeft)); ) {
      this.#set(kLeft, this.#get(at + kLeftBefore));
      const size = this.#get(at + kSize), view = this.#view();
      for (let part = at / kPart; part * kPart < at + size; ++part) view.setUint16(kImages + 2 * part, 0, true);
      this.#worker.call("kal_free", at, size, kPart);
    }
  }

  // ---- the end of the program ----

  #endsAt = (index: number) => kEnds + 4 + index * 4;
  #forgetEnds(at: number) {
    const count = this.#get(kEnds), size = this.#get(at + kSize);
    const rest = Array.from({ length: count }, (_, index) => this.#get(this.#endsAt(index))).filter((each) => each < at || each >= at + size);
    rest.forEach((each, index) => this.#set(this.#endsAt(index), each));
    this.#set(kEnds, rest.length);
  }
  /** Calls a function of a structure that was given to be told of the end. Its image is held: what ends then may be its last holder. */
  #tell(at: number, which: number, stack: number) {
    const image = this.#containing(at), tells = Number(this.#view().getBigUint64(at + which, true));
    if (!image || !tells) return;
    this.#hold(image);
    this.#enter(tells, 0, 0, beneath(stack));
    this.#close(image, stack);
  }
  /**
   * The first function of a task has come back. The program's own ends the program; of any other, whoever asked is told that it uses no
   * image any more.
   */
  returned(isProgram: boolean, address: number, answer: bigint, stack: number) {
    if (isProgram) {
      if (address === this.#program.image.entry) this.#alone(() => this.#exit(Number(BigInt.asIntN(32, answer)), stack));
      return;
    }
    const kTask = 8;
    for (let index = this.#get(kEnds); index-- > 0; ) this.#tell(this.#get(this.#endsAt(index)), kTask, stack);
    const image = this.#containing(address);
    if (image) this.#letGo(image);
  }
  #exit(status: number, stack: number) {
    // Each is taken off before it is called: what runs then may ask for the end again, which goes on from there.
    for (let count; (count = this.#get(kEnds)); ) {
      const kProgram = 16, at = this.#get(this.#endsAt(count - 1));
      this.#set(kEnds, count - 1);
      this.#tell(at, kProgram, stack);
    }
    for (const { at, handle } of [...this.#opened()].reverse())
      if (this.#get(at + kFlags) & kStarted) this.#run(handle, ...kFinishes, stack, at + kOver);
    this.#run(this.#program.image.base, ...kFinishes, stack, kProgramEnds);
    this.#worker.call("kal_exit", status);
  }

  // ---- what is offered ----

  #offered(): Record<Offered, Function> {
    // Each is called with the eight registers that pass arguments and the stack pointer.
    type Given = [number, number, number, number, number, number, number, number, number];
    const offer = (does: (...given: Given) => number | void) =>
      (...given: bigint[]): bigint => BigInt(does(...(given.map((each) => Number(BigInt.asUintN(53, each))) as Given)) ?? 0);
    const opened = (open: () => Found, flags: number, out: number, why: number, room: number, stack: number): number => this.#alone(() => {
      this.#free();
      this.#release(stack);
      this.#put(why, "", room);
      try {
        const image = open();
        if (image.at !== undefined && flags & kGlobal) this.#set(image.at + kFlags, this.#get(image.at + kFlags) | kOffered);
        this.#view().setBigUint64(out, BigInt(image.handle), true);
        if (!(flags & kStopped)) this.#start(image, stack);
        return 0;
      } catch (error) {
        if (!(error instanceof Refused)) throw error;
        this.#release(stack);
        this.#put(why, error.message, room);
        return -1;
      }
    });
    return {
      oki_open: offer((name, flags, out, why, room, _5, _6, _7, stack) =>
        opened(() => this.#open(this.#text(name), flags), flags, out, why, room, stack)),
      oki_open_bytes: offer((bytes, size, name, flags, out, why, room, _7, stack) =>
        opened(() => this.#open(this.#text(name), flags, [], new Uint8Array(this.#memory.buffer).slice(bytes, bytes + size)), flags, out, why, room, stack)),
      oki_start: offer((image, _1, _2, _3, _4, _5, _6, _7, stack) => this.#alone(() => this.#start(this.#found(image), stack))),
      oki_hold: offer((image) => void (image && this.#hold(this.#found(image)))),
      oki_close: this.#closes(),
      oki_at_end: offer((ends) => this.#alone(() => {
        const count = this.#get(kEnds);
        if (count >= kMostEnds || Array.from({ length: count }, (_, index) => this.#get(this.#endsAt(index))).includes(ends)) return;
        this.#set(this.#endsAt(count), ends);
        this.#set(kEnds, count + 1);
      })),
      oki_exit: offer((status, _1, _2, _3, _4, _5, _6, _7, stack) => this.#alone(() => this.#exit(status | 0, stack))),
      oki_symbol: offer((image, name) => this.#symbol(this.#found(image), this.#text(name))),
      oki_find: offer((image, name) => this.#find(image ? this.#found(image) : undefined, this.#text(name))),
      oki_needed: offer((image, index) => this.#needs(this.#found(image))[index]?.handle ?? 0),
      oki_containing: offer((address) => this.#containing(address)?.handle ?? 0),
      oki_name: offer((image) => this.#nameOf(this.#found(image))),
      oki_base: offer((image) => this.#found(image).handle),
      oki_each: offer((each, context, _2, _3, _4, _5, _6, _7, stack) => this.#each(each, context, stack)),
    };
  }

  /** Where the name of an image lies in the memory. */
  #nameOf({ handle, at }: Found): number {
    if (at !== undefined) return at + kOwnName;
    if (handle !== this.#program.image.base) return new Headers(this.#view(), handle).names(kSharedName)[0] ?? 0;
    const kProgramName = kName + kMostName;
    if (!this.#get(kProgramName)) this.#put(kProgramName, this.#worker.startedAs(), kMostName);
    return kProgramName;
  }

  /** Calls a function of the program for each image, until it gives other than 0, and gives that. */
  #each(each: number, context: number, stack: number): number {
    const kEntry = 64, entry = beneath(stack) - kEntry;
    this.#count(kWalks, 1);
    try {
      for (const found of this.#all()) {
        const view = this.#view(), { at, count } = new Headers(view, found.handle), isProgram = found.handle === this.#program.image.base;
        for (const [where, value] of [[0, kEntry], [8, found.handle], [16, found.handle], [24, at], [40, this.#nameOf(found)],
          [48, this.#get(kCame) + 1], [56, this.#get(kGone)]]) view.setBigUint64(entry + where, BigInt(value), true);
        view.setUint32(entry + 32, count, true);
        view.setUint32(entry + 36, isProgram ? kIsProgram : 0, true);
        const answer = Number(BigInt.asIntN(32, this.#enter(each, entry, context, entry)));
        if (answer) return answer;
      }
      return 0;
    } finally {
      this.#count(kWalks, -1);
    }
  }
}

/** Below what whoever called may have under its stack pointer. */
const beneath = (stack: number) => (stack - 256) & ~15;
