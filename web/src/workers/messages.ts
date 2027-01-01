// What the page, its worker (keeper.ts) and the workers of tasks (task.ts) say to each other.
import type { Asked } from "../images.ts";
import type { KernelShare } from "../kernel.ts";
import type { News } from "../libraries.ts";
import type { PageNetworkOptions } from "../page-network.ts";
import type { Code } from "../written.ts";

/** A program as the worker of a task has it. A program that ended leaves its memory to a later one, so each has a number. */
export interface ProgramShare extends News {
  number: number;
  memoryNumber: number;
  moduleNumber: number;
  lenient: boolean;
  /** Said where the worker does not have an instance of the module over the memory. */
  module?: WebAssembly.Module;
  memory?: WebAssembly.Memory;
}

/**
 * What is answered about a library, in the kernel's memory: whether it is there, the number of the file its module is in, its
 * digest, and a text that says why there is none.
 */
export const kAnswer = { state: 0, file: 4, size: 8, digest: 12, why: 76, room: 1100 } as const;
export const kThere = 1, kNotThere = 2;

/** To a worker of tasks: what it has of its own, whether okbc is there to translate, and then a task at a time. */
export type ToTask =
  | { say: "kernel"; kernel: KernelShare; worker: number; stack: number; stackSize: number; translates: boolean }
  /** `isFirst': of the first over its memory; `isMain': the program's main thread, which that of a copy is as well. */
  | { say: "run"; program: ProgramShare; slot: number; isMain: boolean; thread: bigint; isFirst: boolean }
  | { say: "carry on"; program: ProgramShare; slot: number; isMain: boolean; level: number }
  /** To clear parts of a program's memory, once nothing runs in it. */
  | { say: "clear"; memoryNumber: number; parts: [begin: number, end: number][] };

export type FromTask =
  | { say: "start"; program: number; slot: number }
  | { say: "output" }
  | { say: "deeper"; program: number; slot: number; level: number }
  | { say: "spawn"; program: number }
  | { say: "request"; program: number }
  | { say: "outside"; way: number }
  | { say: "secret"; number: number }
  | { say: "copy"; program: number; from: number; thread: bigint }
  /** A library is opened, or called where this worker does not have it; `answer' is where that is to be said. */
  | { say: "library"; program: number; asked: Asked; answer: number }
  /** The program goes to code that it wrote, or has none yet where it goes. */
  | { say: "written"; code?: Code; answer: number }
  | { say: "ended"; program: number; status: number; terminated: number }
  /** Its task is over; `isPlaced': it has an instance of the program's module over the memory. */
  | { say: "left"; slot: number; failure?: string; isPlaced: boolean }
  | { say: "cleared"; bytes: number }
  | { say: "broken"; failure: string };

export interface ToStore {
  kernel: KernelShare;
  worker: number;
  stack: number;
  stackSize: number;
  volume: string;
  from: string;
  capacity: number;
}

export type FromStore = { say: "opened"; error?: string } | { say: "closed" };

export interface ProgramAsked {
  /** The program, or the name of a file that is one. */
  module: WebAssembly.Module | string;
  arguments: string[];
  variables: Record<string, string>;
  /** Names the program is given, and where they are; the first is where it is started. */
  directories: [name: string, path: string][];
  image: string;
  streams: [input: number, output: number, errors: number];
  /** The most memory it may have, in bytes; and whether it needs much, though its image does not say so. */
  memory: number;
  isLarge?: boolean;
}

/** What a program asks about a secret; the bytes are what is to be kept. */
export interface SecretAsked {
  operation: "get" | "put" | "remove";
  service: string;
  account: string;
  bytes: Uint8Array<ArrayBuffer>;
}

/** The files of a volume as they were at one moment; when that was, in milliseconds since 1970. */
export interface Snapshot {
  name: string;
  taken: number;
}

export type ToKeeper =
  /** All workers are ended as they are, and `left' is said. */
  | { say: "leave" }
  | { say: "begin"; stopped: Int32Array; module: WebAssembly.Module; kernelMemory: number; files?: number; reserve?: number; least: number;
      lenient: boolean; trusted: string[]; translator?: string; network?: string; page?: PageNetworkOptions; secrets: boolean; volume?: string; from: string; capacity: number }
  | { say: "ask"; id: number; what: "call"; name: string; values: (number | string | Uint8Array)[] }
  | { say: "ask"; id: number; what: "read"; path: string }
  | { say: "ask"; id: number; what: "run"; program: ProgramAsked }
  | { say: "ask"; id: number; what: "opened" | "save" | "snapshots" | "finish" }
  | { say: "ask"; id: number; what: "network"; carrier?: string }
  | { say: "tell"; name: string; values: (number | string | Uint8Array)[] };

export type FromKeeper =
  | { say: "left" }
  /** There is little memory: what the page has as garbage is to be collected. */
  | { say: "collect" }
  | { say: "noted"; text: string }
  | { say: "translating"; name: string; percent: number }
  | { say: "answer"; id: number; value?: unknown; error?: string }
  | { say: "output"; outlet: number; bytes: Uint8Array<ArrayBuffer> }
  | { say: "secret"; number: number; asked: SecretAsked }
  | { say: "ended"; program: number; status: number; terminated: number; failure?: string };
