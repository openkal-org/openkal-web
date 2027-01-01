// What of a program's memory holds something, a page of 4096 bytes at a time. A page that was never written to is read
// and not touched, so that it takes nothing of the device; most of a stack of 8 MiB is such.

/*
 * In C, as clang 23 compiles it (--target=wasm32 -O2 -msimd128 -matomics -mbulk-memory, its memory imported and shared):
 *
 *   static int holds(const v128_t* at) {
 *       v128_t any = wasm_v128_load(at);
 *       for (int i = 1; i < 4096 / 16; ++i) any = wasm_v128_or(any, wasm_v128_load(at + i));
 *       return wasm_v128_any_true(any);
 *   }
 *   unsigned next(unsigned from, unsigned to) {
 *       for (; from < to; from += 4096) if (holds((const v128_t*)from)) return from;
 *       return to;
 *   }
 *   unsigned clear(unsigned from, unsigned to) {
 *       unsigned count = 0;
 *       for (; from < to; from += 4096) if (holds((const v128_t*)from)) memset((void*)from, 0, 4096), ++count;
 *       return count;
 *   }
 */
const kModule =
  "AGFzbQEAAAABBwFgAn9/AX8CEgEDZW52Bm1lbW9yeQIDAICABAMDAgAABxACBG5leHQAAAVjbGVhcgABCqMCAogBAgJ/AXsgACABSQRAA0AgAP0A" +
  "AAAhBEEAIQMDQCAAIANqIgJB0ABq/QAAACACQUBr/QAAACACQTBq/QAAACACQSBq/QAAACACQRBq/QAAACAE/VD9UP1Q/VD9UCEEIANB0ABqIgNB" +
  "8B9HDQALIAT9UwRAIAAPCyAAQYAgaiIAIAFJDQALCyABC5YBAgN/AXsgACABSQRAA0AgAP0AAAAhBUEAIQQDQCAAIARqIgNB0ABq/QAAACADQUBr" +
  "/QAAACADQTBq/QAAACADQSBq/QAAACADQRBq/QAAACAF/VD9UP1Q/VD9UCEFIARB0ABqIgRB8B9HDQALIAX9UwRAIABBAEGAIPwLACACQQFqIQIL" +
  "IABBgCBqIgAgAUkNAAsLIAIL";

export const kPage = 4096;

interface Sweeper {
  /** The first page from `from' on that holds something, or `to'. */
  next(from: number, to: number): number;
  /** Clears the pages that hold something, and says how many they were. */
  clear(from: number, to: number): number;
}

const module = new WebAssembly.Module(Uint8Array.from(atob(kModule), (letter) => letter.charCodeAt(0)));
const all = new WeakMap<WebAssembly.Memory, Sweeper>();

/** Addresses are of whole pages, and lie in the memory. */
export function sweeper(memory: WebAssembly.Memory): Sweeper {
  const there = all.get(memory);
  if (there) return there;
  const { next, clear } = new WebAssembly.Instance(module, { env: { memory } }).exports as Record<"next" | "clear", (from: number, to: number) => number>;
  const made = { next: (from: number, to: number) => next(from, to) >>> 0, clear };
  all.set(memory, made);
  return made;
}
