// How deep the calls of a program may go in a worker. An engine gives a worker's thread a stack of its own size,
// which is no part of any interface: WebKit's on Apple's systems is 512 KB, a tenth of what a page has. It is
// measured, with a function whose frame is known in the units okbc counts in (okbc, docs/spec/module.md).

// (module (func $f (export "f") (param i32) (result i32) (local 24 x i64)
//   local.get 0  if (result i32)  local.get 0  i32.const 1  i32.sub  call $f  i32.const 1  i32.add
//   else  i32.const 0  end))
const kLocals = 24;
const kProbe = [
  0, 0x61, 0x73, 0x6d, 1, 0, 0, 0,
  1, 6, 1, 0x60, 1, 0x7f, 1, 0x7f,
  3, 2, 1, 0,
  7, 5, 1, 1, 0x66, 0, 0,
  10, 24, 1, 22, 1, kLocals, 0x7e, 0x20, 0, 0x04, 0x7f, 0x20, 0, 0x41, 1, 0x6b, 0x10, 0, 0x41, 1, 0x6a, 0x05, 0x41, 0,
  0x0b, 0x0b,
];
/** Of one frame of it: 16 bytes for each parameter, local and operand, and 128 for the frame. */
const kFrame = 16 * (1 + kLocals + 2) + 128;
const kMost = 1 << 17;

/** The bytes of stack, in those units, that programs may use in the worker this is called in. */
export function roomHere(): number {
  // An engine keeps the code of a module it has seen, optimised, whose frames are smaller than a program's at
  // first: a section without a meaning makes it another module each time.
  const other = crypto.getRandomValues(new Uint8Array(8));
  const module = new WebAssembly.Module(new Uint8Array([...kProbe, 0, 10, 1, 0x72, ...other]));
  const probe = new WebAssembly.Instance(module).exports.f as (depth: number) => number;
  const goes = (depth: number) => {
    try {
      return probe(depth) === depth;
    } catch {
      return false;
    }
  };
  let depth = 64;
  while (depth < kMost && goes(depth * 2)) depth *= 2;
  for (let step = depth / 2; step > depth / 16; step /= 2) if (goes(depth + step)) depth += step;
  // The kernel's calls and the engine's own have a quarter for themselves.
  return Math.floor(depth * kFrame * 3 / 4);
}
