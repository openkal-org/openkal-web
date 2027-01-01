// openkal in a page: files, terminals, and programs translated by okbc that use them.
import { spawn, type Made } from "./workers/agent.ts";
import { keepsFiles } from "./kept.ts";
import { collect, kLeast } from "./memories.ts";
import type { PageNetworkOptions } from "./page-network.ts";
import type { FromKeeper, ProgramAsked, SecretAsked, Snapshot, ToKeeper } from "./workers/messages.ts";

export type { Snapshot };
import { refusal } from "./refusal.ts";

export interface MachineOptions {
  /** The kernel, compiled: `kernel.wasm`. */
  kernel: WebAssembly.Module;
  /**
   * The most the kernel may take for files and the like, in bytes; and the part of it that is files'. Of files that are kept
   * (`volume') more is read again when it is asked for, and without a word 128 MiB of them are in memory at most.
   */
  memory?: number;
  files?: number;
  /**
   * The bytes that all memories, the kernel's and those of programs, may reserve for their largest sizes together. An
   * engine that does not give as much as is asked for is asked for it as the machine begins, where nothing is said.
   */
  reserve?: number;
  /**
   * What each program's memory may grow to at least, in bytes; one that cannot have so much is not begun. 384 MiB where
   * nothing is said, because openkal-musl's allocator before 0.33 takes its first range at a multiple of 256 MiB. Where a
   * device has little for a page and the programs are newer, 160 MiB let more of them run at a time.
   */
  least?: number;
  /**
   * Runs programs though they ask for names that are not provided: those answer "not supported".
   * A program that asks for one is otherwise refused before any of it runs.
   */
  lenient?: boolean;
  /**
   * Where okbc is among the files: a program that is an image no module was made of yet is translated by it
   * as it is first started, and its module kept in the user's cache. Without it such a program is refused.
   */
  translator?: string;
  /**
   * The keys (Ed25519, as hexadecimal digits) of those whose translations are run as they lie in a signed okb.
   * Any other program of an okb is run by a translation of the user's own.
   */
  trusted?: string[];
  /**
   * Where somebody carries to the network for the page: a WebSocket's address (docs/spec/carrier.md).
   * Without it, and without `page', programs reach each other and nothing outside.
   */
  network?: string;
  /**
   * Has the page be its programs' network itself, as far as a browser lets it (docs/spec/network.md): where nobody carries, and
   * while whoever does is away. Programs trust a certificate more for it, by variables of their environment.
   */
  page?: PageNetworkOptions;
  /**
   * What keeps secrets for the user, as a system's keychain does. A page has nothing of the kind by itself; without it
   * programs are told that there is no store.
   */
  secrets?: Secrets;
  /**
   * The name of the file the machine's files are kept in, so that they outlast the page: one of the origin's
   * own, or with Node a path. One page at a time has it. `capacity' is the most it may take of the storage.
   * Without a name the files are gone with the page. A window may have no place for them (`Machine.keepsFiles').
   */
  volume?: string;
  capacity?: number;
  /**
   * The name of a snapshot of the volume (`Machine.takeSnapshot'): the files are as they were then, and what was done since is
   * gone. The snapshots stay. For keeping what there is now as well, a snapshot of it is taken before.
   */
  from?: string;
  /**
   * Told what the programs do not say themselves: why one that another was to start was not begun, since that one learns
   * only that it was not.
   */
  noted?: (text: string) => void;
  /**
   * Told, each second, how much is done of the translation of a program that is started here for the first time, where
   * that takes a while; 100 once it is over. Without it `noted' is told once that there is one.
   */
  translating?: (name: string, percent: number) => void;
}

/**
 * A store of the user's secrets, each under the name of a service and an account. It asks nobody a question while a
 * program waits: what cannot be done without one is rejected, and the program may ask again later.
 */
export interface Secrets {
  /** The secret, or undefined where the name has none. */
  get(service: string, account: string): Promise<Uint8Array | undefined>;
  /** The bytes are overwritten once this is settled. */
  put(service: string, account: string, secret: Uint8Array): Promise<void>;
  /** Whether there was one. */
  remove(service: string, account: string): Promise<boolean>;
}

/** What is given what a program writes. Where that takes a while it says when it is done, and the program waits. */
export type Shown = (bytes: Uint8Array) => void | Promise<void>;

export interface ProgramOptions {
  /** A program translated by okbc, or the name of a file that is one or begins `#!'. */
  module: WebAssembly.Module | string;
  arguments?: string[];
  variables?: Record<string, string>;
  /** Where it is started; the root is given beside it. */
  directory?: string;
  image?: string;
  /** A terminal it reads and writes, or where its output and its errors go. */
  terminal?: Terminal;
  output?: Shown;
  /** It reads what `Program.write' gives it, until `endInput'. Without this its input is at its end. */
  input?: boolean;
  errors?: Shown;
  memory?: number;
}

export interface End {
  status: number;
  /** It did not end by itself: something ended it, and `status' is the number of what. */
  terminated: boolean;
  /** What went wrong in its code, where something did. */
  failure?: string;
}

const kMiB = 1 << 20;

export class Machine {
  #keeper: Made;
  #answers = new Map<number, { resolve(value: any): void; reject(error: Error): void }>();
  #outlets = new Map<number, Shown>();
  #ends = new Map<number, PromiseWithResolvers<End>>();
  #asked = 0;
  /** Not 0 once the keeper, told to leave, has stopped all programs. */
  readonly #programsStopped = new Int32Array(new SharedArrayBuffer(4));
  #left?: ReturnType<typeof setTimeout>;
  #stopped?: Error;
  #noted: (text: string) => void;
  #translating: (name: string, percent: number) => void;
  #secrets?: Secrets;

  /** Whether a machine can have a volume here: a private window of WebKit's keeps nothing. */
  static keepsFiles(): Promise<boolean> {
    return keepsFiles();
  }

  constructor(options: MachineOptions) {
    if ((globalThis as any).crossOriginIsolated === false)
      throw new Error("openkal needs a page that is isolated (Cross-Origin-Opener-Policy: same-origin, " +
        "Cross-Origin-Embedder-Policy: require-corp): its workers share memory");
    this.#noted = options.noted ?? (() => {});
    const begun = new Set<string>();
    this.#translating = options.translating ?? ((name, percent) => {
      if (percent === 100) begun.delete(name);
      else if (!begun.has(name)) this.#noted(`${name} is started here for the first time: it is being translated`);
      if (percent !== 100) begun.add(name);
    });
    this.#secrets = options.secrets;
    this.#keeper = spawn("keeper");
    this.#keeper.listen(
      (message: FromKeeper) => this.#heard(message),
      (error) => this.#stop(error),
    );
    this.#say({
      say: "begin",
      stopped: this.#programsStopped,
      module: options.kernel,
      kernelMemory: options.memory ?? 1024 * kMiB,
      files: options.files ?? (options.volume === undefined ? undefined : 128 * kMiB),
      reserve: options.reserve,
      least: options.least ?? kLeast,
      lenient: options.lenient ?? false,
      secrets: options.secrets !== undefined,
      trusted: options.trusted ?? [],
      translator: options.translator,
      network: options.network,
      page: options.page,
      volume: options.volume,
      from: options.from ?? "",
      capacity: options.capacity ?? Infinity,
    });
    if (options.volume) globalThis.document?.addEventListener("visibilitychange", this.#hidden);
    globalThis.document?.defaultView?.addEventListener("pagehide", this.#gone);
  }

  /**
   * Puts a file where programs find it, in place of what has the name; the directories of its name are made. A large one is
   * given piece by piece, and is not found before the last of them.
   */
  async putFile(path: string, bytes: Uint8Array | string | AsyncIterable<Uint8Array>, { executable = false } = {}): Promise<void> {
    const pieces = typeof bytes === "string" ? [new TextEncoder().encode(bytes)] : bytes instanceof Uint8Array ? [bytes] : bytes;
    const number = await this.#call("page_new_file", executable ? 1 : 0);
    const kSome = 1 << 20;
    try {
      let error = 0;
      for await (const piece of pieces)
        for (let at = 0; at < piece.length && !error; at += kSome)
          error = await this.#call("page_add_to_file", number, piece.slice(at, at + kSome));
      if ((error ||= await this.#call("page_name_file", number, path))) throw refusal(path, error);
    } finally {
      this.#say({ say: "tell", name: "page_close_file", values: [number] });
    }
  }

  /** A directory, and those its name goes through. */
  async putDirectory(path: string): Promise<void> {
    const error = await this.#call("page_put_directory", path);
    if (error) throw refusal(path, error);
  }

  /** A name that leads to another one. */
  async putLink(path: string, target: string): Promise<void> {
    const error = await this.#call("page_put_link", path, target);
    if (error) throw refusal(path, error);
  }

  /** How long a file is, or undefined where there is none. */
  async fileSize(path: string): Promise<number | undefined> {
    const size = await this.#call("page_file_size", path);
    return size < 0 ? undefined : size;
  }

  /**
   * Has somebody else carry to the network, at a WebSocket's address, or the page itself, where there is none. Programs go on;
   * the connections they have end. It fails where nobody is there, and all is as it was.
   */
  changeNetwork(carrier?: string): Promise<void> {
    return this.#ask({ what: "network", carrier });
  }

  readFile(path: string): Promise<Uint8Array> {
    return this.#ask({ what: "read", path });
  }

  /** A terminal: `shown` is given what programs write to it. */
  async terminal(columns: number, rows: number, shown: Shown): Promise<Terminal> {
    const number = await this.#call("page_new_terminal", columns, rows);
    this.#outlets.set(number, shown);
    return new Terminal(number, (name, ...values) => this.#say({ say: "tell", name, values }));
  }

  async run(options: ProgramOptions): Promise<Program> {
    const outlet = async (to: Shown | undefined) => {
      const number = await this.#call("page_new_outlet");
      this.#outlets.set(number, to ?? (() => {}));
      return number;
    };
    const streams: ProgramAsked["streams"] = options.terminal
      ? [options.terminal.number, options.terminal.number, options.terminal.number]
      : [options.input ? await this.#call("page_new_inlet") : await outlet(undefined), await outlet(options.output), await outlet(options.errors ?? options.output)];
    const directory = options.directory ?? "/";
    const number: number = await this.#ask({
      what: "run",
      program: {
        module: options.module,
        arguments: options.arguments ?? ["program"],
        variables: options.variables ?? {},
        directories: [[directory, directory], ["/", "/"]],
        image: options.image ?? "/program",
        streams,
        memory: options.memory ?? 4096 * kMiB,
      },
    });
    const ended = this.#end(number).promise;
    const tell = (name: string, ...values: (number | Uint8Array)[]) => this.#say({ say: "tell", name, values });
    if (!options.terminal) void ended.then(() => streams.forEach((stream) => tell("page_close", stream)));
    return new Program(number, ended, streams[0], tell);
  }

  /**
   * The files are there: what the volume has was read. It fails where that cannot be. The answer is how many bytes of files
   * there is room for where they are in memory only; those of a volume have what the browser gives the page.
   */
  opened(): Promise<number> {
    return this.#ask({ what: "opened" });
  }

  /** Everything that was done so far is written where the volume is kept, which happens every second as well. */
  save(): Promise<void> {
    return this.#ask({ what: "save" });
  }

  /**
   * Gives a name, of 255 bytes at most, to the files as they are now. Programs go on, and it is of one moment. What is done
   * after changes nothing in it, and takes room beside it until it is removed.
   */
  async takeSnapshot(name: string): Promise<void> {
    const error = await this.#call("page_take_snapshot", name);
    if (error) throw refusal(`the snapshot ${name}`, error);
    await this.save();
  }

  async removeSnapshot(name: string): Promise<void> {
    const error = await this.#call("page_remove_snapshot", name);
    if (error) throw refusal(`the snapshot ${name}`, error);
    await this.save();
  }

  /** In the order they were taken in. */
  snapshots(): Promise<Snapshot[]> {
    return this.#ask({ what: "snapshots" });
  }

  /** Ends everything that runs. What was done before is written first. */
  async close(): Promise<void> {
    globalThis.document?.removeEventListener("visibilitychange", this.#hidden);
    await this.#ask({ what: "finish" }).catch(() => {});
    this.#leave();
  }

  /** Ends everything where it is, as the end of the page would: what was not saved is lost. */
  abandon() {
    globalThis.document?.removeEventListener("visibilitychange", this.#hidden);
    this.#leave();
  }

  /** The keeper ends its workers before it is ended: nobody else knows what is on its way to them. */
  #leave() {
    if (this.#left) return;
    const kPatience = 6000;
    this.#left = setTimeout(() => void this.#keeper.end(), kPatience);
    globalThis.document?.defaultView?.removeEventListener("pagehide", this.#gone);
    this.#say({ say: "leave" });
  }

  // In WebKit a worker that computes goes on after its page is gone, in the process the next page is given, with its memory.
  // The page's workers are ended as soon as this returns, so the keeper is waited for until it has stopped the programs.
  #gone = ({ persisted }: PageTransitionEvent) => {
    if (persisted) return;
    this.abandon();
    const kPatience = 100, begun = performance.now();
    while (!Atomics.load(this.#programsStopped, 0) && performance.now() - begun < kPatience);
  };

  // A page that is not seen may be ended at any moment, without being told.
  #hidden = () => {
    if (document.hidden) void this.save().catch((error) => this.#noted(String(error)));
  };

  /** The kernel or its worker failed: nothing goes on, and whoever waits for something learns why. */
  #stop(error: unknown) {
    this.#stopped = error instanceof Error ? error : new Error(String(error));
    this.abandon();
    for (const { reject } of this.#answers.values()) reject(this.#stopped);
    this.#answers.clear();
    for (const { resolve } of this.#ends.values())
      resolve({ status: -1, terminated: true, failure: this.#stopped.message });
    this.#noted(this.#stopped.message);
  }

  #say(message: ToKeeper) {
    this.#keeper.post(message);
  }

  #ask(asked: { what: "read"; path: string } | { what: "network"; carrier?: string } | { what: "run"; program: ProgramAsked }
       | { what: "opened" | "save" | "snapshots" | "finish" }
       | { what: "call"; name: string; values: (number | string | Uint8Array)[] }): Promise<any> {
    const id = ++this.#asked;
    return new Promise((resolve, reject) => {
      if (this.#stopped) return reject(this.#stopped);
      this.#answers.set(id, { resolve, reject });
      this.#say({ say: "ask", id, ...asked });
    });
  }

  #call(name: string, ...values: (number | string | Uint8Array)[]): Promise<number> {
    return this.#ask({ what: "call", name, values });
  }

  #heard(message: FromKeeper) {
    if (this.#left) {
      if (message.say !== "left") return;
      clearTimeout(this.#left);
      return void this.#keeper.end();
    }
    switch (message.say) {
      case "answer": {
        const waiting = this.#answers.get(message.id);
        this.#answers.delete(message.id);
        if (message.error !== undefined) waiting?.reject(new Error(message.error));
        else waiting?.resolve(message.value);
        return;
      }
      case "noted":
        return this.#noted(message.text);
      case "collect":
        return collect();
      case "translating":
        return this.#translating(message.name, message.percent);
      case "secret":
        return void this.#secret(message.number, message.asked);
      case "output":
        return void this.#output(message.outlet, message.bytes);
      case "ended": {
        const { status, terminated, failure } = message;
        this.#end(message.program).resolve({ status, terminated: terminated !== 0, failure });
      }
    }
  }

  async #output(outlet: number, bytes: Uint8Array) {
    const { length } = bytes;
    try {
      await this.#outlets.get(outlet)?.(bytes);
    } finally {
      this.#say({ say: "tell", name: "page_taken", values: [outlet, length] });
    }
  }

  async #secret(number: number, { operation, service, account, bytes }: SecretAsked) {
    const kNone = 0, kAgain = 2, kNotFound = 9;
    let error = kNone, found = new Uint8Array(0);
    try {
      const secrets = this.#secrets!;
      if (operation === "put") await secrets.put(service, account, bytes);
      else if (operation === "remove") error = await secrets.remove(service, account) ? kNone : kNotFound;
      else {
        const kept = await secrets.get(service, account);
        if (kept) found = new Uint8Array(kept);
        else error = kNotFound;
      }
    } catch (refused) {
      this.#noted(`a secret of ${service}: ${refused instanceof Error ? refused.message : refused}`);
      error = kAgain;
    }
    this.#say({ say: "tell", name: "page_secret_answer", values: [number, error, found] });
    found.fill(0);
    bytes.fill(0);
  }

  // Of a program it is asked for once and there once, whichever is first; the second takes it.
  #end(program: number): PromiseWithResolvers<End> {
    const there = this.#ends.get(program);
    if (there) this.#ends.delete(program);
    const end = there ?? Promise.withResolvers<End>();
    if (!there) this.#ends.set(program, end);
    return end;
  }
}

export class Terminal {
  readonly number: number;
  #tell: (name: string, ...values: (number | string | Uint8Array)[]) => void;

  constructor(number: number, tell: (name: string, ...values: (number | string | Uint8Array)[]) => void) {
    this.number = number;
    this.#tell = tell;
  }
  /** Keys, as the bytes a terminal sends for them. */
  type(keys: string | Uint8Array) {
    this.#tell("page_given", this.number, keys);
  }
  resize(columns: number, rows: number) {
    this.#tell("page_resized", this.number, columns, rows);
  }
  close() {
    this.#tell("page_close", this.number);
  }
}

export class Program {
  readonly number: number;
  readonly ended: Promise<End>;
  readonly #input: number;
  readonly #tell: (name: string, ...values: (number | Uint8Array)[]) => void;

  constructor(number: number, ended: Promise<End>, input: number,
              tell: (name: string, ...values: (number | Uint8Array)[]) => void) {
    this.number = number;
    this.ended = ended;
    this.#input = input;
    this.#tell = tell;
  }
  /** Bytes for it to read, where it was begun with `input'; and that there are no more. */
  write(bytes: Uint8Array | string) {
    this.#tell("page_given", this.#input, typeof bytes === "string" ? new TextEncoder().encode(bytes) : bytes);
  }
  endInput() {
    this.#tell("page_close", this.#input);
  }
  /** Ends it from outside. */
  end() {
    this.#tell("page_end", this.number);
  }
}
