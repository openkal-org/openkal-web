// What a module written by okbc says of itself (okbc, docs/spec/module.md).

export interface Image {
  format: number;
  base: number;
  end: number;
  entry: number;
  /** The number of its translation; of the first it says none. */
  translation?: number;
  /** Where the word lies that stops the program as it computes. */
  stop?: number;
  /** And the one by which a program that computes hears that it was asked for something (M-29). */
  asked?: number;
  /** The names it asks for. */
  imports: string[];
  /** Those it can do without, and the words of the image that hold their addresses. */
  weak: { name: string; at: number[] }[];
  /** What the engine must have beyond WebAssembly's core, threads and vectors. */
  needs: string[];
  /** The libraries it was made with, by the names it needs them by, and where each lies. */
  libraries?: { name: string; at: number; sha256?: string }[];
  /** A program that libraries may come to as it runs (M-28). */
  opens?: boolean;
  /** Of such a library: the name others need it by. */
  library?: string;
  /** Of code that a program wrote: where it is entered, and the beginning and the end of each part it was made of (M-30). */
  written?: number[];
  read?: number[];
  /** Of one that goes together with others as it is loaded: those it needs, and the words that its names of others are added to. */
  needed?: string[];
  bound?: Bound[];
}

/** A name of another image: of a version where it was linked with one, and the image's own where the program has none of it. */
export interface Bound {
  name: string;
  weak?: boolean;
  version?: string;
  own?: number;
  at: number[];
}

const kFormat = 1;

export function imageOf(module: WebAssembly.Module): Image {
  const [section] = WebAssembly.Module.customSections(module, "okbc");
  if (!section) throw new Error("not a module written by okbc: it has no section `okbc'");
  const said = JSON.parse(new TextDecoder().decode(section));
  if (said.format !== kFormat)
    throw new Error(`a module of format ${said.format}, and this runner knows ${kFormat}`);
  const image: Image = { weak: [], imports: [], needs: [], ...said };
  const lacking = image.needs.filter((need) => !engineHas(need));
  if (lacking.length) throw new Error(`this engine does not have what the module needs: ${lacking.join(", ")}`);
  return image;
}

/** Has everything that computes in the memory of a program end within a turn of the loop it is in. WebKit does not end a worker before. */
export function stop({ stop }: Image, memory: WebAssembly.Memory) {
  if (stop !== undefined) Atomics.store(new Int32Array(memory.buffer), stop / 4, 1);
}
export function isStopped({ stop }: Image, memory: WebAssembly.Memory): boolean {
  return stop !== undefined && Atomics.load(new Int32Array(memory.buffer), stop / 4) !== 0;
}

/** Has the program look, at the next turn of a loop, whether it was asked to end: one that keeps such requests for itself. */
export function ask({ asked }: Image, memory: WebAssembly.Memory) {
  if (asked !== undefined) Atomics.store(new Int32Array(memory.buffer), asked / 4, 1);
}

/** Whether it is a module that can be run here. */
export function isImage(module: WebAssembly.Module): boolean {
  try {
    imageOf(module);
    return true;
  } catch {
    return false;
  }
}

/**
 * Whether the engine has a feature by okbc's word for it. `fused-madd': `f64x2.relaxed_madd' rounds
 * once, which the instruction leaves open and the image does not.
 */
export function engineHas(need: string): boolean {
  switch (need) {
    case "fused-madd": return fuses();
    case "wide-arithmetic": return WebAssembly.validate(kWide);
    default: return false;
  }
}

// (func (param i64 i64) (result i64 i64) local.get 0, local.get 1, i64.mul_wide_u)
const kWide = new Uint8Array([
  0, 97, 115, 109, 1, 0, 0, 0, 1, 8, 1, 0x60, 2, 0x7e, 0x7e, 2, 0x7e, 0x7e, 3, 2, 1, 0,
  10, 10, 1, 8, 0, 0x20, 0, 0x20, 1, 0xfc, 22, 0x0b,
]);

// (func (export "f") (param f64 f64 f64) (result f64) the first lane of f64x2.relaxed_madd)
const kFused = new Uint8Array([
  0, 97, 115, 109, 1, 0, 0, 0, 1, 8, 1, 0x60, 3, 0x7c, 0x7c, 0x7c, 1, 0x7c, 3, 2, 1, 0,
  7, 5, 1, 1, 0x66, 0, 0, 10, 22, 1, 20, 0,
  0x20, 0, 0xfd, 20, 0x20, 1, 0xfd, 20, 0x20, 2, 0xfd, 20, 0xfd, 0x87, 0x02, 0xfd, 33, 0, 0x0b,
]);

function fuses(): boolean {
  if (!WebAssembly.validate(kFused)) return false;
  const { f } = new WebAssembly.Instance(new WebAssembly.Module(kFused)).exports as any;
  // (1 + e)(1 - e) - 1 is -e * e where it is rounded once, and 0 where twice.
  const e = 2 ** -30;
  return f(1 + e, 1 - e, -1) === -e * e;
}

/**
 * The functions a module is given: the kernel's own, called with nothing between, and for a name the
 * kernel does not have one that refuses. A module that cannot do without such a name is refused, unless
 * `lenient` says that the name will not be called or may answer "not supported". A name of the loader
 * (`oki_...`) has no such answer.
 */
export function namesFor(
  module: WebAssembly.Module,
  image: Image,
  openkal: ReadonlyMap<string, Function>,
  lenient: boolean,
): Record<string, Function> {
  const names: Record<string, Function> = {};
  const missing: string[] = [];
  for (const { module: from, name } of WebAssembly.Module.imports(module)) {
    if (from !== "kal") continue;
    const own = openkal.get(name);
    if (own) {
      names[name] = own;
      continue;
    }
    if (!image.weak.some((weak) => weak.name === name)) missing.push(name);
    const answer = countsBytes.has(name) ? -kNotSupported : givesNumber.has(name) ? 0n : kNotSupported;
    names[name] = () => answer;
  }
  if (missing.some((name) => !lenient || name.startsWith("oki_")))
    throw new Error(`the program needs what is not provided here: ${missing.join(", ")}`);
  return names;
}

/** Tells the image, in the memory it was placed in, which of its weak names it does not have. */
export function clearLacking(image: Image, openkal: ReadonlyMap<string, Function>, memory: WebAssembly.Memory) {
  const view = new DataView(memory.buffer);
  for (const { name, at } of image.weak)
    if (!openkal.has(name)) for (const word of at) view.setBigUint64(word, 0n, true);
}

const kNotSupported = 7n;

/** The operations, of the interfaces that are not here, whose result is a count or a negated error. */
const countsBytes = new Set(["kal_secret_get", "kal_debug_symbolize"]);
/** And those whose result is an address or a size, and zero where there is none. */
const givesNumber = new Set(["kal_exec_alloc", "kal_exec_alloc_at", "kal_exec_granularity"]);
