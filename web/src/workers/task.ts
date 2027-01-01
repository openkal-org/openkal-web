// A worker that runs tasks of programs, one after another.
import { maker } from "./agent.ts";
import { clearLacking, imageOf, isStopped, namesFor, type Image } from "../image.ts";
import { guestOf, Kernel, kLeft, type Guest } from "../kernel.ts";
import { kPage, sweeper } from "../sweep.ts";
import type { FromTask, ProgramShare, ToTask } from "./messages.ts";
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
let program = 0;
let room: number | undefined;
/**
 * The memories of programs that this worker had, each in the one object it came in first. WebKit before 2026-11-19 reaches
 * an instance's memory by that object as the memory grows, and fails where the object was collected before the instance.
 * They need not be given up: a worker that had a memory that is not used again is ended.
 */
const memories = new Map<number, WebAssembly.Memory>();
/** The instances this worker has, by the number of the memory: the next task over it, or the next program of the module, takes less than another one. */
const places = new Map<number, { moduleNumber: number; module: WebAssembly.Module; image: Image; guest: Guest }>();

/** An instance of the program's module over its memory, as a new one is. */
function placed(program: ProgramShare, isFirst: boolean, thread: bigint): Guest {
  const { memoryNumber, moduleNumber, lenient } = program, own = kernel!;
  const before = places.get(memoryNumber), there = before?.moduleNumber === moduleNumber ? before : undefined;
  if (there?.guest.renew) {
    there.guest.renew(isFirst, thread);
    return there.guest;
  }
  const module = program.module ?? there!.module, image = imageOf(module), memory = memories.get(memoryNumber)!;
  const guest = guestOf(module, memory, namesFor(module, image, own.openkal, lenient), isFirst, own.exports.page_deeper, (room ??= roomHere()), thread);
  places.set(memoryNumber, { moduleNumber, module, image, guest });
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
  let failure: string | undefined;
  try {
    const isFirst = message.say === "run" && message.isFirst;
    own.guest = placed(message.program, isFirst, message.say === "run" ? message.thread : 0n);
    if (isFirst) clearLacking(places.get(memoryNumber)!.image, own.openkal, memory);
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
