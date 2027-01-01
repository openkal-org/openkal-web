// Workers, as a page has them and as Node does. Messages go at once; what is received is received only
// when the receiver's code has returned.

export interface Port {
  post(message: unknown, transfer?: Transferable[]): void;
  listen(handler: (message: any) => void, failed?: (error: unknown) => void): void;
}
/**
 * Of a worker that was made here. `end' takes it away, as it is, once it has received what it was sent: WebKit before 2026
 * keeps a memory for good that is on its way to a worker as that is ended. Nothing it says after is heard.
 */
export interface Made extends Port {
  end(): Promise<void>;
}
interface Ended extends Port {
  end(): void;
}

interface NodeWorker {
  postMessage(message: unknown, transfer?: Transferable[]): void;
  on(event: string, handler: (value: any) => void): void;
  terminate?(): void;
  unref(): void;
}

interface NodeThreads {
  Worker: new (entry: URL) => NodeWorker;
  parentPort: NodeWorker | null;
}

const node: NodeThreads | undefined =
  (globalThis as any).process?.getBuiltinModule?.("node:worker_threads");

function portOfNode(worker: NodeWorker): Ended {
  return {
    post: (message, transfer) => worker.postMessage(message, transfer),
    listen(handler, failed) {
      worker.on("message", handler);
      if (failed) worker.on("error", failed);
    },
    end: () => worker.terminate?.(),
  };
}

function portOfPage(worker: Worker | DedicatedWorkerGlobalScope): Ended {
  return {
    post: (message, transfer) => worker.postMessage(message, transfer ?? []),
    listen(handler, failed) {
      worker.onmessage = (event: MessageEvent) => handler(event.data);
      if (failed) worker.onerror = (event: any) => failed(event.message ?? event);
    },
    end: () => {
      if ("terminate" in worker) worker.terminate();
    },
  };
}

/** What a worker says of each message as it has it. */
const kHas = "has";
/** A worker that does not say so is ended after so many ms all the same. */
const kPatience = 5000;
const all = new Set<Made>();

/** The worker of this name, whose module lies beside this one: as it is written, or beside the bundle this one is part of. */
export function spawn(name: "keeper" | "task" | "store"): Made {
  const entry = new URL(`./${name}${import.meta.url.endsWith(".ts") ? ".ts" : ".js"}`, import.meta.url);
  const port = node ? portOfNode(new node.Worker(entry)) : portOfPage(new Worker(entry, { type: "module" }));
  const ends = Promise.withResolvers<void>();
  let onTheirWay = 0, isEnding = false, late: ReturnType<typeof setTimeout> | undefined;
  const over = () => {
    clearTimeout(late);
    port.end();
    all.delete(made);
    ends.resolve();
  };
  const made: Made = {
    post(message, transfer) {
      if (isEnding) return;
      ++onTheirWay;
      port.post(message, transfer);
    },
    listen: (handler, failed) => port.listen((message) => {
      if (message !== kHas) return isEnding ? undefined : handler(message);
      if (!--onTheirWay && isEnding) over();
    }, (error) => isEnding ? over() : failed?.(error)),
    end() {
      if (!isEnding) {
        isEnding = true;
        if (onTheirWay) late = setTimeout(over, kPatience);
        else over();
      }
      return ends.promise;
    },
  };
  all.add(made);
  return made;
}

/** Ends all workers that were made here. */
export async function endAll(): Promise<void> {
  await Promise.all([...all].map((made) => made.end()));
}

/** Whoever made this worker. */
export function maker(): Port {
  const port = node ? portOfNode(node.parentPort!) : portOfPage(globalThis as any);
  return {
    post: port.post,
    listen: (handler, failed) => port.listen((message) => {
      port.post(kHas);
      handler(message);
    }, failed),
  };
}

declare interface DedicatedWorkerGlobalScope {
  postMessage(message: unknown, transfer?: Transferable[]): void;
  onmessage: ((event: MessageEvent) => void) | null;
  onerror: ((event: any) => void) | null;
}
