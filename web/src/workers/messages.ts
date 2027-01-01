// What the page, its worker (keeper.ts) and the workers of tasks (task.ts) say to each other.
import type { KernelShare } from "../kernel.ts";

export interface ProgramShare {
  number: number;
  module: WebAssembly.Module;
  memory: WebAssembly.Memory;
  /** Which one it is: a program that ended leaves its memory to a later one. */
  memoryNumber: number;
  lenient: boolean;
}

/** To a worker of tasks: what it has of its own, and then a task at a time. */
export type ToTask =
  | { say: "kernel"; kernel: KernelShare; worker: number; stack: number; stackSize: number }
  | { say: "measure" }
  | { say: "run"; program: ProgramShare; slot: number; thread: bigint; isFirst: boolean }
  | { say: "carry on"; program: ProgramShare; slot: number; level: number };

export type FromTask =
  | { say: "start"; program: number; slot: number }
  | { say: "measured"; units: number }
  | { say: "output" }
  | { say: "deeper"; program: number; slot: number; level: number }
  | { say: "spawn"; program: number }
  | { say: "request"; program: number }
  | { say: "outside"; way: number }
  | { say: "secret"; number: number }
  | { say: "copy"; program: number; from: number; thread: bigint }
  | { say: "ended"; program: number; status: number; terminated: number }
  | { say: "left"; slot: number; failure?: string }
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
  | { say: "begin"; module: WebAssembly.Module; kernelMemory: number; files?: number; reserve?: number; least: number;
      lenient: boolean; trusted: string[]; translator?: string; network?: string; secrets: boolean; volume?: string; from: string; capacity: number; room?: number }
  | { say: "ask"; id: number; what: "call"; name: string; values: (number | string | Uint8Array)[] }
  | { say: "ask"; id: number; what: "read"; path: string }
  | { say: "ask"; id: number; what: "run"; program: ProgramAsked }
  | { say: "ask"; id: number; what: "opened" | "save" | "snapshots" | "finish" }
  | { say: "tell"; name: string; values: (number | string | Uint8Array)[] };

export type FromKeeper =
  | { say: "noted"; text: string }
  /** What there is for memories, as it was measured: a page's next machine need not ask. */
  | { say: "room"; units: number }
  | { say: "translating"; name: string; percent: number }
  | { say: "answer"; id: number; value?: unknown; error?: string }
  | { say: "output"; outlet: number; bytes: Uint8Array<ArrayBuffer> }
  | { say: "secret"; number: number; asked: SecretAsked }
  | { say: "ended"; program: number; status: number; terminated: number; failure?: string };
