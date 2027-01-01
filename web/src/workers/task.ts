// A worker that runs tasks of programs, one after another.
import { maker } from "./agent.ts";
import { clearLacking, imageOf, isStopped, type Image } from "../image.ts";
import { Images, type Asked, type Library, type Worker } from "../images.ts";
import { guestOf, Kernel, kLeft, type Guest } from "../kernel.ts";
import { kPage, sweeper } from "../sweep.ts";
import { kAnswer, kThere, type FromTask, type ProgramShare, type ToTask } from "./messages.ts";
import { roomHere } from "./room.ts";

const keeper = maker();
const say = (message: FromTask, transfer?: Transferable[]) => keeper.post(message, transfer);

/** What an error says and where it was; not every engine has the first in the second. */
function told(error: unknown): string {
  if (!(error instanceof Error)) return String(error);
  const { stack = "" } = error;
  return stack.includes(error.message) ? stack : `${error}\n${stack}`;
}

/** What an environment that numbers such ends would say of it: see `cause' in src/types.cppm. */
function causeOf(failure: string): number {
  const kIllegal = 4, kArithmetic = 8, kMemory = 11;
  if (/unreachable/i.test(failure)) return kIllegal;
  if (/divi|overflow|unrepresentable|out of range/i.test(failure) && !/stack|memory/i.test(failure))
    return kArithmetic;
  return kMemory;
}

let kernel: Kernel | undefined;
let beginStack = () => {};
let program = 0, task = 0;
let room: number | undefined;
/** Whether the task this worker has now is its program's first. */
const isMain = new WebAssembly.Global({ value: "i32", mutable: true }, 0);
/**
 * The memories of programs that this worker had, each in the one object it came in first. WebKit before 2026-11-19 reaches
 * an instance's memory by that object as the memory grows, and fails where the object was collected before the instance.
 * They need not be given up: a worker that had a memory that is not used again is ended.
 */
const memories = new Map<number, WebAssembly.Memory>();
/** The instances this worker has, by the number of the memory: the next task over it, or the next program of the module, takes less than another one. */
const places = new Map<number, { moduleNumber: number; module: WebAssembly.Module; image: Image; images: Images; number: number; guest: Guest }>();

/** The libraries it has, by their digests, and the digests by what tells their files. */
const libraries = new Map<string, Library>(), digests = new Map<string, string>();

/** Has the page's worker find a library's module, or have it made, and waits. */
function bring(asked: Asked): Library | string {
  const own = kernel!, { exports } = own, at = exports.page_take(kAnswer.room) >>> 0;
  const here = () => new DataView(own.memory.buffer, at, kAnswer.room);
  here().setInt32(kAnswer.state, 0, true);
  say({ say: "library", program, asked, answer: at }, "bytes" in asked ? [asked.bytes.buffer] : []);
  Atomics.wait(new Int32Array(own.memory.buffer), (at + kAnswer.state) / 4, 0);
  const view = here(), words = new TextDecoder(), file = view.getInt32(kAnswer.file, true);
  const isThere = view.getInt32(kAnswer.state, true) === kThere, digest = words.decode(own.bytes(at + kAnswer.digest, 64).slice());
  const why = words.decode(own.bytes(at + kAnswer.why, view.getInt32(kAnswer.size, true)).slice());
  exports.page_give_back(at);
  if (!isThere) return why;
  try {
    const bytes = own.whole(exports.page_length_of(file), (offset, to, room) => exports.page_read_file(file, offset, to, room));
    const module = new WebAssembly.Module(bytes), library = { digest, module, image: imageOf(module) };
    libraries.set(digest, library);
    if ("key" in asked && asked.key) digests.set(asked.key, digest);
    return library;
  } catch (error) {
    return `${"name" in asked ? asked.name : "a library"}: ${(error as Error).message}`;
  } finally {
    exports.page_close_file(file);
  }
}

const loader = (own: Kernel): Worker => ({
  libraries, digests, bring,
  call(name, ...given) {
    const all = given.map(BigInt);
    while (all.length < 9) all.push(0n);
    return own.openkal.get(name)!(...all);
  },
  startedAs: () => own.text((to, room) => own.exports.page_started_as(program, to, room)),
  task: () => task,
});

/** An instance of the program's module over its memory, as a new one is. */
function placed(program: ProgramShare, isFirst: boolean, thread: bigint): Guest {
  const { number, memoryNumber, moduleNumber, lenient } = program, own = kernel!;
  const before = places.get(memoryNumber), there = before?.moduleNumber === moduleNumber ? before : undefined;
  if (there?.guest.renew) {
    if (there.number !== number) there.images.renewed();
    there.number = number;
    there.guest.renew(isFirst, thread);
    return there.guest;
  }
  const module = program.module ?? there!.module, image = imageOf(module), memory = memories.get(memoryNumber)!;
  const images = new Images(own.openkal, { module, image }, memory, lenient, loader(own));
  const guest = guestOf(module, memory, images, isFirst, own.exports.page_deeper, (room ??= roomHere()), isMain, thread);
  places.set(memoryNumber, { moduleNumber, module, image, images, number, guest });
  return guest;
}

keeper.listen((message: ToTask) => {
  if (message.say === "kernel") {
    const { worker, stack, stackSize } = message;
    beginStack = () => kernel!.exports._emscripten_wasm_worker_initialize(worker, stack, stackSize);
    kernel = new Kernel(message.kernel, {
      start: (slot) => say({ say: "start", program, slot }),
      deeper: (slot, level) => say({ say: "deeper", program, slot, level }),
      output: () => say({ say: "output" }),
      spawn: (number) => say({ say: "spawn", program: number }),
      request: (number) => say({ say: "request", program: number }),
      outside: (way) => say({ say: "outside", way }),
      secret: (number) => say({ say: "secret", number }),
      copy: (number, thread) => say({ say: "copy", program: number, from: program, thread }),
      ended: (number, status, terminated) =>
        say({ say: "ended", program: number, status, terminated }),
    });
    return;
  }
  if (message.say === "clear") {
    const { clear } = sweeper(memories.get(message.memoryNumber)!);
    return say({ say: "cleared", bytes: message.parts.reduce((all, [begin, end]) => all + clear(begin, end) * kPage, 0) });
  }
  const { slot } = message;
  const level = message.say === "carry on" ? message.level : 0;
  const { memoryNumber, number } = message.program;
  if (!memories.has(memoryNumber)) memories.set(memoryNumber, message.program.memory!);
  const memory = memories.get(memoryNumber)!, own = kernel!;
  // The stack is this worker's own in the kernel's memory; a task before may have left it anywhere.
  beginStack();
  program = number;
  task = slot;
  for (const digest of message.program.gone ?? []) libraries.delete(digest);
  for (const { keys, digest, module } of message.program.libraries ?? []) {
    if (!libraries.has(digest)) libraries.set(digest, { digest, module, image: imageOf(module) });
    for (const key of keys) digests.set(key, digest);
  }
  let failure: string | undefined;
  try {
    const isFirst = message.say === "run" && message.isFirst;
    own.guest = placed(message.program, isFirst, message.say === "run" ? message.thread : 0n);
    const { image, images } = places.get(memoryNumber)!;
    isMain.value = Number(message.isMain);
    if (isFirst) clearLacking(image, images.names, memory);
    if (level) own.exports.page_carry_on(slot, level);
    else own.exports.page_run(slot);
  } catch (error) {
    // A program that is over goes no further, and that is no failure of its own.
    const image = places.get(memoryNumber)?.image;
    if (error !== kLeft && !(image && isStopped(image, memory))) failure = told(error);
  }
  if (failure !== undefined && own.exports.page_is_broken()) return say({ say: "broken", failure });
  own.guest = undefined;
  beginStack();
  if (level) own.exports.page_helper_left(slot, level, failure === undefined ? 0 : causeOf(failure));
  else if (failure === undefined) own.exports.page_over(slot);
  else own.exports.page_failed(slot, causeOf(failure));
  say({ say: "left", slot, failure, isPlaced: places.get(memoryNumber)?.moduleNumber === message.program.moduleNumber });
});
