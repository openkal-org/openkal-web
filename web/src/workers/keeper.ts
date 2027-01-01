// The page's worker: it has the kernel, makes the workers tasks run in and takes them away, and passes on
// what the page asks and is told. It never waits, so that it can always be asked.
import { endAll, maker, spawn, type Made } from "./agent.ts";
import { ask, imageOf, isImage, namesFor, stop, type Image } from "../image.ts";
import { copied, kLoader, type Asked } from "../images.ts";
import { Libraries, type Library, type Those, type Told } from "../libraries.ts";
import { kLarge, kPassing, kSmall, Memories, NoMemory, type Part } from "../memories.ts";
import { Network } from "../network.ts";
import type { PageNetworkOptions } from "../page-network.ts";
import { digestOf, entered, type Readable } from "../okb.ts";
import { Kernel, type KernelShare } from "../kernel.ts";
import { refusal } from "../refusal.ts";
import { kPage, sweeper } from "../sweep.ts";
import { Translations } from "../translations.ts";
import { Trust } from "../trust.ts";
import { codeOf, isSame, kExecutable, type Code } from "../written.ts";
import {
  kAnswer, kNotThere, kThere, type FromKeeper, type FromStore, type FromTask, type ProgramAsked, type ProgramShare, type Snapshot,
  type ToKeeper, type ToStore, type ToTask,
} from "./messages.ts";

interface TaskWorker {
  port: Made;
  /** Its own in the kernel's memory. */
  stack: number;
  slot: number;
  program: number;
  /**
   * Memories of programs it ran, and the module it has an instance of over each: an engine has them for as long as this worker
   * has not collected them.
   */
  has: Map<WebAssembly.Memory, number>;
  told: Told;
  /** The memory it clears. */
  clears?: WebAssembly.Memory;
  /** It is ended once its task is over, and not kept for the next. */
  ends: boolean;
}

interface Program {
  module: WebAssembly.Module;
  memory: WebAssembly.Memory;
  image: Image;
  /** The slot of its first task: its main thread. */
  main: number;
  tasks: Set<TaskWorker>;
  libraries: Those;
  failure?: string;
  /** It is over, and its tasks are leaving. */
  end?: { status: number; terminated: number; late: ReturnType<typeof setTimeout> };
}

const page = maker();
const say = (message: FromKeeper, transfer?: Transferable[]) => page.post(message, transfer);

const kTaskStack = 262144;
const kIdle = 6; // workers that are kept for the next task
const kPatience = 300; // ms a task has to leave after its program is over
// openkal's `kal_err_no_memory' and `kal_err_not_program'
const kNoMemory = 4, kNotSupported = 7, kNotProgram = 14;

/** An image that okbc did not write a module from. To whoever started it this is not that it is no program: a shell reads that as a script. */
class NotTranslated extends Error {}

let kernel: Kernel;
/** What a program may ask for: openkal's functions, and the loader's. */
let provided: ReadonlyMap<string, Function>;
let memories: Memories;
let share: KernelShare;
let lenient = false;
let trusted: string[] = [];
/** Where okbc is among the files, for images that no module was made of yet. */
let translator: string | undefined;
let translations: Translations;
let network: Network | undefined;
/** Whom programs trust, where the page is their network. */
let trust: Trust | undefined;
const programs = new Map<number, Program>();
const libraries = new Libraries((digest) => [...programs.values()].some((program) => program.libraries.has(digest)));
/**
 * Modules by the file they are, as it was: programs that are started again are not compiled again. The ones that were
 * not started for longest are given up beyond so many bytes, of which an engine holds two and a half times as many.
 */
const modules = new Map<string, { module: Promise<WebAssembly.Module>; size: number }>();
const kModules = 192 << 20;
/** Tells a module from the others, in every worker; and which one a memory had last. */
const numbers = new WeakMap<WebAssembly.Module, number>();
const hadLast = new WeakMap<WebAssembly.Memory, number>();
let moduleCount = 0;
const idle: TaskWorker[] = [];
let workers = 0;
/** Where the page looks whether the programs were stopped, as it leaves. */
let programsStopped: Int32Array | undefined;
/** No worker is made any more. */
let isLeaving = false;

const toTask = (worker: TaskWorker, message: ToTask) => worker.port.post(message);

function newWorker(): TaskWorker {
  const stack = kernel.exports.page_take(kTaskStack) >>> 0;
  const worker: TaskWorker = { port: spawn("task"), stack, slot: 0, program: 0, has: new Map(), told: new Map(), ends: false };
  worker.port.listen(
    (message: FromTask) => heard(worker, message),
    (error) => gone(worker, String(error)),
  );
  toTask(worker, {
    say: "kernel", kernel: share, worker: ++workers, stack, stackSize: kTaskStack, translates: !!translator,
  });
  return worker;
}

/** A worker that is not needed any more. One that is stopped as it runs may go on for a moment, on its stack. */
function endWorker(worker: TaskWorker, isRunning = false) {
  const kMoment = 10_000;
  void worker.port.end().then(() => setTimeout(() => kernel.exports.page_give_back(worker.stack), isRunning ? kMoment : 0));
}

/** A program that keeps requests to end for itself has one: it finds it as it next waits, or computes. */
function requested(number: number) {
  kernel.exports.page_requested(number);
  const program = programs.get(number);
  if (program) ask(program.image, program.memory);
}

function start(number: number, slot: number, { level = 0, thread = 0n, isFirst = false } = {}) {
  const program = programs.get(number);
  if (isLeaving) return;
  if (!program) return kernel.exports.page_retire(slot);
  const { module, memory } = program, moduleNumber = numberOf(module);
  // One that has an instance of it over this memory needs no other.
  const suits = idle.findIndex(({ has }) => has.get(memory) === moduleNumber);
  const worker = suits < 0 ? idle.shift() ?? newWorker() : idle.splice(suits, 1)[0];
  worker.slot = slot;
  worker.program = number;
  program.tasks.add(worker);
  const share: ProgramShare = {
    number, moduleNumber, memoryNumber: memories.numberOf(memory), lenient,
    ...(worker.has.get(memory) === moduleNumber ? {} : { module, memory }), ...libraries.news(worker.told, program.libraries),
  };
  worker.has.set(memory, moduleNumber);
  const isMain = slot === program.main;
  toTask(worker, level ? { say: "carry on", program: share, slot, isMain, level } : { say: "run", program: share, slot, isMain, thread, isFirst });
}

function numberOf(module: WebAssembly.Module): number {
  if (!numbers.has(module)) numbers.set(module, ++moduleCount);
  return numbers.get(module)!;
}

/** It has nothing to do. Those that had nothing to do for longest are ended where there are too many. */
function rests(worker: TaskWorker) {
  if (worker.ends) return endWorker(worker);
  idle.push(worker);
  if (idle.length > kIdle) endWorker(idle.shift()!);
}

const kSome = 65536;
let outputAt = 0; // room for a number and for bytes

/** Takes what was written, in the order it was written in by whichever worker, and passes it to the page. */
function passOn() {
  const { exports } = kernel;
  outputAt ||= exports.page_take(4 + kSome) >>> 0;
  for (let size; (size = exports.page_output(outputAt + 4, kSome, outputAt)) > 0; ) {
    const [outlet] = new Uint32Array(kernel.bytes(outputAt, 4).slice().buffer);
    const bytes = kernel.bytes(outputAt + 4, size).slice() as Uint8Array<ArrayBuffer>;
    const before = overheard.get(outlet);
    if (before === undefined) {
      say({ say: "output", outlet, bytes }, [bytes.buffer]);
      continue;
    }
    before.hear(new TextDecoder().decode(bytes));
    exports.page_taken(outlet, size);
  }
}

function heard(worker: TaskWorker, message: FromTask) {
  switch (message.say) {
    case "start":
      return start(message.program, message.slot);
    case "deeper":
      return start(message.program, message.slot, { level: message.level });
    case "output":
      return passOn();
    case "spawn":
      return void begin(message.program).catch(note);
    case "request":
      return requested(message.program);
    case "outside":
      return network?.stirred(message.way);
    case "secret":
      return askSecret(message.number);
    case "library":
      return void library(message.program, message.asked).then((found) => {
        worker.told.set(found.digest, new Set(found.found.keys));
        answerAbout(message.answer, found);
      }, (error) => answerAbout(message.answer, error instanceof Error ? error.message : String(error)));
    case "written":
      return void written(message.code).then(
        (found) => answerAbout(message.answer, { digest: "", found }),
        (error) => answerAbout(message.answer, error instanceof Error ? error.message : String(error)));
    case "copy":
      return void copy(message.program, message.from, message.thread).catch(note);
    case "ended":
      return ended(message.program, message.status, message.terminated);
    case "broken":
      // The lock is held for good, and what it guards is half done. The page is told by the error.
      throw new Error(`the kernel stopped: ${message.failure}`);
    case "left": {
      const program = programs.get(worker.program);
      if (program && message.failure) program.failure ??= message.failure;
      const number = worker.program;
      if (program && !message.isPlaced) worker.has.set(program.memory, 0);
      left(worker);
      rests(worker);
      if (program?.end && !program.tasks.size) finish(number, program);
      return;
    }
    case "cleared": {
      const memory = worker.clears!;
      worker.clears = undefined;
      if (!memories.keep(memory, message.bytes)) {
        worker.ends = true;
        memories.drop(memory);
      }
      tellShared();
      rests(worker);
    }
  }
}

function left(worker: TaskWorker) {
  programs.get(worker.program)?.tasks.delete(worker);
  worker.program = 0;
  worker.slot = 0;
}

// A worker that is no more, by itself or by us; what its task held is let go.
function gone(worker: TaskWorker, failure?: string) {
  const program = programs.get(worker.program);
  if (program && failure) program.failure ??= failure;
  if (worker.clears) memories.drop(worker.clears), tellShared();
  const { slot, program: number } = worker;
  if (slot) kernel.exports.page_retire(slot);
  left(worker);
  if (failure && slot) kernel.exports.page_end(number);
}

function ended(number: number, status: number, terminated: number) {
  const program = programs.get(number);
  if (!program || program.end) return;
  memories.ending(program.memory);
  // Its tasks leave as they next ask the kernel anything or begin a turn of a loop; one that does neither is taken away.
  stop(program.image, program.memory);
  program.end = { status, terminated, late: setTimeout(() => finish(number, program), kPatience) };
  if (!program.tasks.size) finish(number, program);
}

/** Nothing of it runs any more, or nothing but what is taken away. */
function finish(number: number, program: Program) {
  const { memory, failure, tasks } = program, { status, terminated, late } = program.end!;
  clearTimeout(late);
  const parts = memories.toClear(memory, writtenOf(number, memory)), isQuiet = !tasks.size;
  for (const worker of [...tasks]) {
    gone(worker);
    endWorker(worker, true);
  }
  programs.delete(number);
  // What its other workers wrote last may not have been told of yet.
  passOn();
  kernel.exports.page_forget(number);
  const own = awaited.get(number);
  awaited.delete(number);
  own?.({ status, terminated, failure });
  // Whoever started another one learns how it ended, and not what went wrong in it.
  if (!own && failure) note(`program ${number} ended by ${status}: ${failure}`);
  // It is cleared by a worker that ran in it, while others go on. One that is taken away may write on for a moment, and its
  // memory is not used again.
  const at = isQuiet ? idle.findLastIndex(({ has }) => has.has(memory)) : -1;
  if (at < 0) return memories.drop(memory);
  const [worker] = idle.splice(at, 1);
  worker.clears = memory;
  toTask(worker, { say: "clear", memoryNumber: memories.numberOf(memory), parts });
}

/** The parts of a program's memory that may hold something; the others read as zero. */
function writtenOf(number: number, { buffer }: WebAssembly.Memory): Part[] {
  const { exports } = kernel, parts: Part[] = [];
  for (let at = 0; ; ) {
    const begin = exports.page_written_from(number, at), end = exports.page_written_to(number, at);
    if (begin === end || begin >= buffer.byteLength) return parts;
    // A stack that no task has begun on yet may lie behind what there is of the memory. It is gone through by pages.
    parts.push([Math.floor(begin / kPage) * kPage, Math.min(Math.ceil(end / kPage) * kPage, buffer.byteLength)]);
    at = end;
  }
}

/** Has the kernel clear, before a program has it, what may hold something of the one before. */
function tellHoles(number: number, memory: WebAssembly.Memory) {
  for (const [begin, end] of memories.holes(memory)) kernel.exports.page_unclean(number, begin, end);
}

// A worker that waits for a task collects nothing, and what it had of a program before is there until it does.
// Those that had one of a memory that is not used again are ended, and the engine has its range back.
function dropped(memory: WebAssembly.Memory) {
  for (const worker of idle.filter(({ has }) => has.has(memory))) {
    idle.splice(idle.indexOf(worker), 1);
    endWorker(worker);
  }
  for (const { tasks } of programs.values())
    for (const worker of tasks) worker.ends ||= worker.has.has(memory);
}

/** Puts the program in a memory of its own, and starts it. */
async function place(number: number, module: WebAssembly.Module, most: number, isLarge = false) {
  const image = imageOf(module);
  // One that asks for what is not there is refused before any of it runs.
  namesFor(module, image, provided, lenient);
  const kLargeImage = 16 << 20;
  const had = numberOf(module), memory = await memories.make(image.end, most, isLarge || image.end > kLargeImage ? kLarge : kSmall,
    (memory) => hadLast.get(memory) === had);
  hadLast.set(memory, had);
  const slot = begunIn(memory, () => {
    // Where the image lies is all of a hole that is not cleared as it is given out.
    for (const [begin, end] of memories.holes(memory))
      if (begin < image.end) new Uint8Array(memory.buffer).fill(0, begin, Math.min(end, image.end));
    tellHoles(number, memory);
    return kernel.exports.page_begin(number, image.base, image.end, image.entry, memories.largest(memory));
  });
  programs.set(number, { module, memory, image, main: slot, tasks: new Set(), libraries: libraries.openedBy(module) });
  start(number, slot, { isFirst: true });
}

/** What there is for all programs, where they share it: by that one of them sees how many it may begin at a time. */
function tellShared() {
  const { all, left } = memories.shared ?? { all: 0, left: 0 };
  kernel.exports.page_shared(all, left);
}

/** What `begin' says the first task's slot is; the memory is given up where there is none. */
function begunIn(memory: WebAssembly.Memory, begin: () => number): number {
  tellShared();
  try {
    const slot = begin();
    if (slot) return slot;
    throw new NoMemory("the program could not be begun");
  } catch (error) {
    memories.ending(memory);
    memories.drop(memory);
    tellShared();
    throw error;
  }
}

/** Begins a program in a copy of another one's memory, with the thread register of the task that asked for it. */
async function copy(number: number, from: number, thread: bigint) {
  try {
    const { module, image, memory: whose, libraries: those } = programs.get(from)!, had = numberOf(module);
    const parts = writtenOf(number, whose);
    const memory = await memories.make(parts.at(-1)![1], most, kPassing, (memory) => hadLast.get(memory) === had);
    hadLast.set(memory, had);
    const slot = begunIn(memory, () => {
      // Of a stack most was never written to, and the memory is clear.
      const all = new Uint8Array(memory.buffer), others = new Uint8Array(whose.buffer), { next } = sweeper(whose), kSome = 16 * kPage;
      // What the modules and their runner share lies before all of them.
      for (const [begin, end] of [[0, image.base] as Part, ...parts])
        for (let at = begin; (at = next(at, end)) < end; at += kSome) all.set(others.subarray(at, Math.min(at + kSome, end)), at);
      copied(memory);
      tellHoles(number, memory);
      return kernel.exports.page_begin_copy(number);
    });
    programs.set(number, { module, memory, image, main: slot, tasks: new Set(), libraries: new Map(those) });
    start(number, slot, { thread });
  } catch (error) {
    programs.delete(number);
    if (kernel.exports.page_refused(number, kNoMemory)) throw error;
  }
}

function readable(size: number, some: (offset: number, to: number, room: number) => number): Readable {
  return {
    size,
    read: (at, length) => {
      const whole = Math.max(0, Math.min(length, size - at));
      return kernel.whole(whole, (offset, to, room) => some(at + offset, to, Math.min(room, whole - offset)));
    },
  };
}

/** The file a program is to be started from. */
function programFile(number: number): Readable {
  const { exports } = kernel;
  return readable(exports.page_program_file_size(number), (at, to, room) => exports.page_read_program_file(number, at, to, room));
}

// Programs that no other one started: who waits for their end; and what those of the keeper's own say.
interface Ended {
  status: number;
  terminated: number;
  failure?: string;
}
const awaited = new Map<number, (end: Ended) => void>();

/** What okbc says: how much of its work is done, over itself on one line, and why it did not do it. */
class Overheard {
  #said = "";
  readonly #told: (percent: number) => void;
  constructor(told: (percent: number) => void) {
    this.#told = told;
  }
  hear(some: string) {
    this.#said = (this.#said + some).slice(-2000);
    const percent = this.#said.match(/.*\rokbc: (\d+)%/s)?.[1];
    if (percent) this.#told(+percent);
  }
  get reason(): string {
    return this.#said.replaceAll(/\r(okbc: \d+%| *\r)/g, "");
  }
}
const overheard = new Map<number, Overheard>();

/** Has okbc write a module from an image, as a program like any other, and keeps it among the user's own. */
async function translate(own: string, digest: string, image: Uint8Array, okbc: string, told: (percent: number) => void): Promise<Translated> {
  const from = `${own}/${digest}.image`, to = `${own}/${digest}.new`;
  putFile(from, image);
  try {
    await okbcs([from, "-o", to, "--partial", "--quiet", "--progress"], okbc, told);
    const module = await withFile(to, compiled);
    return { module, path: translations.keep(own, digest, to, module) };
  } finally {
    kernel.call("page_remove", from);
    kernel.call("page_remove", to);
  }
}

/** Runs okbc; throws what it says where it does not do what it is asked. */
async function okbcs(asked: string[], okbc: string, told: (percent: number) => void) {
  const { exports } = kernel, outlet = exports.page_new_outlet(), heard = new Overheard(told);
  overheard.set(outlet, heard);
  try {
    const number = await run({
      module: okbc, arguments: ["okbc", ...asked], variables: {}, directories: [["/", "/"]], image: okbc, streams: [outlet, outlet, outlet],
      memory: 2 ** 32, isLarge: true,
    });
    const { status, failure } = await new Promise<Ended>((ended) => awaited.set(number, ended));
    if (status) throw new Error(failure || heard.reason || `okbc ended with ${status}`);
  } finally {
    overheard.delete(outlet);
    exports.page_close(outlet);
  }
}

/** A module, and the file it was read from. */
interface Translated {
  module: WebAssembly.Module;
  path: string;
}
const translating = new Map<string, { ended: Promise<Translated>; percent: number }>();

/**
 * The module an image was translated to, by what the image is; it is translated where it was not yet. `what' it is, and
 * the name it was `started' by.
 */
async function translatedAs(number: number, digest: string, what: string, started: string,
                            image: () => Promise<Uint8Array>): Promise<Translated> {
  const own = translations.ofUser(number), key = `${own}/${digest}`;
  let going = translating.get(key);
  if (!going) {
    const begun = going = { percent: 0, ended: undefined! as Promise<Translated> };
    let path = "";
    begun.ended = translations.find(own, digest, (from) => withFile(path = from, compiled)).then(async (module) => {
      if (module) return { module, path };
      if (!translator) throw new NotTranslated(`${what} is not translated yet, and there is no okbc here to do it (${digest})`);
      try {
        return await translate(own, digest, await image(), translator, (percent) => void (begun.percent = percent));
      } catch (error) {
        if (error instanceof NoMemory) throw error;
        throw new NotTranslated(`${what} could not be translated: ${(error as Error).message}`);
      }
    }).finally(() => translating.delete(key));
    translating.set(key, going);
  }
  // A large program takes a while; whoever waits is told what for, and how far it is.
  let told = -1;
  const name = started.split("/").at(-1)!.replace(/\.ok[be]$/, "");
  const { ended } = going, tell = (percent: number) => {
    if (percent !== told) say({ say: "translating", name, percent: told = percent });
  };
  const often = setInterval(() => tell(going.percent), 1000);
  try {
    return await ended;
  } finally {
    clearInterval(often);
    if (told >= 0) tell(100);
  }
}

async function moduleOfOkb(number: number, file: Readable, started: string): Promise<WebAssembly.Module> {
  const image = await entered(file, started, trusted);
  const brought = await image.translated();
  if (brought) {
    const module = await WebAssembly.compile(brought);
    // One that was made for another runner than this is as if there were none.
    if (isImage(module)) return module;
  }
  return (await translatedAs(number, image.sha256, image.name, started, () => image.content())).module;
}

// ---- libraries that programs open ----

/** The library a file holds, or one that the program opened before, its module made where there is none yet. */
async function library(number: number, asked: Asked): Promise<{ digest: string; found: Library }> {
  const program = programs.get(number);
  if (!program) throw new Error("the program is over");
  if ("digest" in asked) {
    // The program opened it, so it has it, and that one is not given up.
    const found = program.libraries.get(asked.digest)!;
    return { digest: asked.digest, found };
  }
  const { name, bytes, key } = asked, begins = String.fromCharCode(...bytes.subarray(0, 4));
  const whole: Readable = { size: bytes.length, read: (at, length) => bytes.slice(at, at + length) };
  const isOkb = begins === "PK\x03\x04", image = isOkb ? await entered(whole, name, trusted) : undefined;
  const digest = image ? image.sha256 : await digestOf(bytes);
  let found = libraries.get(digest);
  if (!found) {
    if (begins === "\0asm") found = madeOf(await WebAssembly.compile(bytes), bytes);
    else if (image || String.fromCharCode(...bytes.subarray(0, 4), ...bytes.subarray(8, 16)) === "\x7fELF\0OPENKAL") {
      const brought = await image?.translated(), made = brought && await WebAssembly.compile(brought);
      if (made && isImage(made)) found = madeOf(made, brought);
      else {
        const { module, path } = await translatedAs(number, digest, image?.name ?? name, name, async () => image ? image.content() : bytes);
        found = { module, size: await withFile(path, ({ size }) => size), keys: new Set(), open: () => kernel.call("page_open_file", path) };
      }
    } else throw new Error(`${name}: it is no image of openkal`);
  }
  program.libraries.set(digest, found);
  libraries.opened(program.module, digest, found, key);
  return { digest, found };
}
function madeOf(module: WebAssembly.Module, bytes: Uint8Array): Library {
  return { module, size: bytes.length, keys: new Set(), open: () => {
    const number = kernel.exports.page_new_file(0);
    kernel.call("page_add_to_file", number, bytes);
    return number;
  } };
}

// ---- code that programs write ----

/** The modules made of code, for every program that writes the same at the same place; those that were asked for last are at the end. */
const ofCode: { at: number; address?: number; read: number[]; code: Uint8Array; made: Library }[] = [];
const kCode = 2048;

/** The module of the code that a program wrote from where it is entered, or of none; made by okbc where there is none yet. */
async function written(code: Code = { at: 65536, bytes: new Uint8Array(), address: 0 }): Promise<Library> {
  const { at, bytes, address } = code;
  const index = ofCode.findIndex((each) => each.at === at && each.address === address && isSame(each.code, codeOf(each.read, bytes, at)));
  const found = index < 0 ? await moduleOfCode(code) : ofCode.splice(index, 1)[0];
  ofCode.push(found);
  if (ofCode.length > kCode) ofCode.shift();
  return found.made;
}
let codeCount = 0;
async function moduleOfCode({ at, bytes, address }: Code): Promise<(typeof ofCode)[number]> {
  if (!translator) throw new Error("the program runs code that it wrote, and there is no okbc here to translate it");
  const name = `/tmp/.okbc-${++codeCount}`, entry = address ? ["--entry", String(address)] : [];
  putFile(name, bytes);
  try {
    await okbcs([name, "--written-at", String(at), ...entry, "-o", `${name}.wasm`, "--partial", "--quiet"], translator, () => {});
    return await withFile(`${name}.wasm`, async (file) => {
      const all = file.read(0, file.size) as Uint8Array<ArrayBuffer>, module = await WebAssembly.compile(all), { read = [] } = imageOf(module);
      return { at, address, read, code: codeOf(read, bytes, at), made: madeOf(module, all) };
    });
  } finally {
    kernel.call("page_remove", name);
    kernel.call("page_remove", `${name}.wasm`);
  }
}

/** Tells the worker that waits for it. */
function answerAbout(at: number, answer: { digest: string; found: Library } | string) {
  const view = new DataView(kernel.memory.buffer, at, kAnswer.room), put = (where: number, text: string) => {
    const bytes = new TextEncoder().encode(text).subarray(0, kAnswer.room - where);
    kernel.bytes(at + where, bytes.length).set(bytes);
    return bytes.length;
  };
  const file = typeof answer === "string" ? 0 : answer.found.open();
  if (typeof answer !== "string") put(kAnswer.digest, answer.digest);
  view.setInt32(kAnswer.file, file, true);
  view.setInt32(kAnswer.size, put(kAnswer.why, typeof answer === "string" ? answer : file < 0 ? "its module is gone" : ""), true);
  const state = new Int32Array(kernel.memory.buffer, at + kAnswer.state, 1);
  Atomics.store(state, 0, typeof answer === "string" || file < 0 ? kNotThere : kThere);
  Atomics.notify(state, 0);
}

/** The module a program's file is, or that its image was translated to. */
function moduleOf(number: number): Promise<WebAssembly.Module> {
  const { exports } = kernel;
  const started = kernel.text((to, room) => exports.page_started_as(number, to, room));
  const file = programFile(number), begins = String.fromCharCode(...file.read(0, 4));
  // Of an okb the name says which program of it is meant. Any other file is one program by all its names.
  const isOkb = begins === "PK\x03\x04";
  const key = `${exports.page_program_file_identity(number)} ${exports.page_program_file_changed(number)} ${isOkb ? started : ""}`;
  const known = modules.get(key);
  if (known) {
    modules.delete(key);
    modules.set(key, known);
    return known.module;
  }
  const module = (async () => {
    if (begins === "\0asm") return compiled(file);
    if (begins === "\x7fELF") {
      // An image of openkal says so in the bytes that ELF leaves open; the kernel looks for the same.
      if (String.fromCharCode(...file.read(8, 8)) !== "\0OPENKAL")
        throw new Error(`${started} is a program of another system, and no image of openkal`);
      const image = file.read(0, file.size);
      return (await translatedAs(number, await digestOf(image), started, started, async () => image)).module;
    }
    if (isOkb) return moduleOfOkb(number, file, started);
    throw new Error("not a program");
  })();
  modules.set(key, { module, size: file.size });
  module.catch(() => modules.delete(key));
  let all = 0;
  for (const [each, { size }] of [...modules].reverse()) if ((all += size) > kModules && each !== key) modules.delete(each);
  return module;
}

let most = 0; // what a program that another one starts may have of memory

async function begin(number: number, isLarge = false) {
  try {
    await place(number, await moduleOf(number), most, isLarge);
  } catch (error) {
    const why = error instanceof NoMemory ? kNoMemory : error instanceof NotTranslated ? kNotSupported : kNotProgram;
    // One that was ended as it was started is nobody's failure; whoever started it knows.
    if (kernel.exports.page_refused(number, why)) throw error;
  }
}

/** Has the page asked about a secret, and leaves nothing of it in the kernel's memory. */
function askSecret(number: number) {
  const { exports } = kernel;
  const size = exports.page_secret_asked(number, 0, 0) >>> 0;
  if (!size) return;
  const at = exports.page_take(size) >>> 0;
  exports.page_secret_asked(number, at, size);
  const there = kernel.bytes(at, size), all = there.slice();
  there.fill(0);
  exports.page_give_back(at);
  const service = all.subarray(2, 2 + all[1]), rest = all.subarray(2 + all[1]);
  const words = new TextDecoder();
  say({ say: "secret", number, asked: {
    operation: (["get", "put", "remove"] as const)[all[0]], service: words.decode(service),
    account: words.decode(rest.subarray(1, 1 + rest[0])), bytes: rest.slice(1 + rest[0]),
  } });
  all.fill(0);
}

const note = (error: unknown) => say({ say: "noted", text: error instanceof Error ? error.message : String(error) });

async function run(asked: ProgramAsked): Promise<number> {
  const number = kernel.exports.page_new_program() as number;
  most ||= asked.memory;
  for (const value of asked.arguments) kernel.call("page_argument", number, value);
  const variables = trust ? await trust.given(asked.variables) : asked.variables;
  for (const [name, value] of Object.entries(variables))
    kernel.call("page_variable", number, name, value);
  for (const [name, path] of asked.directories) {
    kernel.call("page_put_directory", path);
    kernel.call("page_directory", number, name, path);
  }
  asked.streams.forEach((outlet, which) => kernel.call("page_stream", number, which, outlet));
  try {
    if (typeof asked.module === "string") {
      const error = kernel.call("page_file", number, asked.module);
      if (error) throw refusal(asked.module, error, kernel.text((to, room) => kernel.exports.page_led_to(number, to, room)));
      await begin(number, asked.isLarge);
      if (!programs.has(number)) throw new Error(`${asked.module} was ended before it began`);
    } else {
      kernel.call("page_image", number, asked.image);
      await place(number, asked.module, asked.memory, asked.isLarge);
    }
  } catch (error) {
    programs.delete(number);
    kernel.exports.page_forget(number);
    throw error;
  }
  return number;
}

/** A file by its name, as long as `using' it takes; one that takes its place meanwhile is another. */
async function withFile<Made>(path: string, using: (file: Readable) => Made | Promise<Made>): Promise<Made> {
  const { exports } = kernel, number = kernel.call("page_open_file", path);
  if (number < 0) throw refusal(path, -number);
  try {
    return await using(readable(exports.page_length_of(number), (offset, to, room) => exports.page_read_file(number, offset, to, room)));
  } finally {
    exports.page_close_file(number);
  }
}

/** Puts a file at a name, some at a time. */
function putFile(path: string, bytes: Uint8Array) {
  const { exports } = kernel, number = exports.page_new_file(0);
  const kSome = 1 << 20;
  try {
    let error = 0;
    for (let at = 0; at < bytes.length && !error; at += kSome) error = kernel.call("page_add_to_file", number, bytes.subarray(at, at + kSome));
    if ((error ||= kernel.call("page_name_file", number, path))) throw refusal(path, error);
  } finally {
    exports.page_close_file(number);
  }
}

/** The module a file is, which the engine is given some at a time. */
function compiled(file: Readable): Promise<WebAssembly.Module> {
  const kSome = 1 << 20;
  let at = 0;
  const bytes = new ReadableStream({
    pull(to) {
      const some = file.read(at, kSome);
      at += some.length;
      if (some.length) to.enqueue(some);
      else to.close();
    },
  });
  return WebAssembly.compileStreaming(new Response(bytes, { headers: { "Content-Type": "application/wasm" } }));
}

let opened: Promise<void> = Promise.resolve();
let closed: Promise<void> = Promise.resolve();
let hasVolume = false;
/** How many bytes of files are in memory at most. */
let held = 0;

/** Has the volume read from where it is kept, by a worker that then writes what changes. */
function openVolume(volume: string, from: string, capacity: number) {
  if (isLeaving) return;
  hasVolume = true;
  const store = spawn("store");
  const ends = Promise.withResolvers<void>();
  closed = ends.promise;
  opened = new Promise((resolve, reject) => {
    let isOpen = false;
    const failed = (why: string) => {
      // Programs wait for what it was to read and write. The page is told by the error.
      if (isOpen) throw new Error(`the kernel stopped: the worker of the volume failed: ${why}`);
      reject(new Error(why));
      ends.resolve();
    };
    store.listen((message: FromStore) => {
      if (message.say === "closed") {
        void store.end();
        ends.resolve();
      } else if (message.error === undefined) {
        isOpen = true;
        resolve();
      } else failed(message.error);
    }, (error) => failed(String(error)));
  });
  const asked: ToStore = {
    kernel: share, worker: ++workers, stack: kernel.exports.page_take(kTaskStack) >>> 0,
    stackSize: kTaskStack, volume, from, capacity,
  };
  store.post(asked);
  // What was there is the volume until something is written.
  if (from) opened = opened.then(save);
}

/** Everything that was done so far is where it is kept, if it is kept anywhere. */
async function save() {
  if (!hasVolume) return;
  const { exports } = kernel;
  const ticket = exports.page_store_ask();
  while (exports.page_store_settled() < ticket) await new Promise((resolve) => setTimeout(resolve, 2));
  const error = exports.page_store_refusal();
  if (error) throw refusal("the volume could not be written", error);
}

/** The snapshots there are, in the order they were taken in. */
function snapshots(): Snapshot[] {
  const { exports } = kernel, kTime = 8, kLongest = 255;
  const at = exports.page_take(kTime + kLongest) >>> 0, all: Snapshot[] = [];
  for (;;) {
    const size = exports.page_snapshot(all.length, at + kTime, kLongest, at);
    if (!size) break;
    const bytes = kernel.bytes(at, kTime + size).slice();
    all.push({ name: new TextDecoder().decode(bytes.subarray(kTime)), taken: new DataView(bytes.buffer).getFloat64(0, true) });
  }
  exports.page_give_back(at);
  return all;
}

// What is said before the volume was read waits for that, in the order it was said in.
let waiting: ToKeeper[] | undefined;

page.listen((message: ToKeeper) => {
  if (message.say === "leave") {
    isLeaving = true;
    for (const { image, memory } of programs.values()) stop(image, memory);
    if (programsStopped) Atomics.store(programsStopped, 0, 1);
    return void endAll().then(() => say({ say: "left" }));
  }
  if (waiting) waiting.push(message);
  else heardFromPage(message);
});

function answer(id: number, asked: Promise<unknown>) {
  asked.then((value) => say({ say: "answer", id, value }), (error) =>
    say({ say: "answer", id, error: error instanceof Error ? error.message : String(error) }));
}

async function begins(message: ToKeeper & { say: "begin" }) {
  lenient = message.lenient;
  trusted = message.trusted;
  translator = message.translator;
  programsStopped = message.stopped;
  memories = new Memories(message.least, message.reserve, dropped, () => say({ say: "collect" }));
  share = { module: message.module, memory: await memories.kernels(message.kernelMemory) };
  kernel = new Kernel(share, {
    start: () => {},
    deeper: () => {},
    // Asked with the lock held, by a key that was typed or a program that ended: answered after.
    spawn: (number) => queueMicrotask(() => void begin(number).catch(note)),
    request: (number) => queueMicrotask(() => requested(number)),
    outside: (way) => queueMicrotask(() => network?.stirred(way)),
    secret: () => {},
    copy: () => {},
    memoryOf: (number) => programs.get(number)?.memory,
    output: () => queueMicrotask(passOn),
    ended: (...end) => queueMicrotask(() => ended(...end)),
  });
  kernel.exports.__wasm_call_ctors();
  provided = new Map([...kernel.openkal, ...[...kExecutable, ...kLoader].map((name) => [name, () => 0n] as const)]);
  translations = new Translations(kernel);
  // Files have three quarters of it, or what was said.
  held = Math.min(message.files ?? Infinity, memories.largest(share.memory) * 0.75);
  kernel.exports.page_volume_limit(held);
  kernel.exports.page_secrets(Number(message.secrets));
  if (message.volume) openVolume(message.volume, message.from, message.capacity);
  if (message.network || message.page) beginNetwork({ carrier: message.network, page: message.page });
}

function beginNetwork(which: { carrier?: string; page?: PageNetworkOptions }): Network {
  network = new Network(kernel, {
    ...which,
    there: (servers) => {
      // The C library asks the name servers this file names.
      const text = servers.map((server) => `nameserver ${server}\n`).join("");
      opened.then(() => putFile("/etc/resolv.conf", new TextEncoder().encode(text))).catch(note);
    },
    gone: () => note(`the network is away: nobody carries to it${which.page ? ", and the page does what it can" : ""}`),
  });
  if (network.authority)
    trust = new Trust(network.authority, {
      read: (path) => withFile(path, (file) => file.read(0, file.size)).catch(() => undefined),
      write: putFile,
    });
  return network;
}

function heardFromPage(message: ToKeeper) {
  switch (message.say) {
    case "begin":
      waiting = [];
      return void begins(message).then(() => opened).catch((error) => {
        if (kernel) return; // the files are not there, and what is asked is told so
        opened = Promise.reject(error);
        opened.catch(() => {});
      }).then(() => {
        const said = waiting!;
        waiting = undefined;
        said.forEach(heardFromPage);
      });
    case "tell":
      return void kernel?.call(message.name, ...message.values);
    case "ask": {
      const { id } = message;
      switch (message.what) {
        case "opened": return answer(id, opened.then(() => hasVolume ? Infinity : held));
        case "save": return answer(id, opened.then(save));
        case "snapshots": return answer(id, opened.then(snapshots));
        case "network": return answer(id, (network ?? beginNetwork({})).change(message.carrier));
        case "finish":
          kernel.exports.page_store_finish();
          return answer(id, closed);
        case "run": return answer(id, opened.then(async () => {
          const number = await run(message.program);
          awaited.set(number, (end) => say({ say: "ended", program: number, ...end }));
          return number;
        }));
        case "read": return answer(id, opened.then(() => withFile(message.path, (file) => file.read(0, file.size))));
        case "call": return answer(id, opened.then(() => kernel.call(message.name, ...message.values)));
      }
    }
  }
}
