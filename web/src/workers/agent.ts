// Workers, as a page has them and as Node does. Messages go at once; what is received is received only
// when the receiver's code has returned.

export interface Port {
  post(message: unknown, transfer?: Transferable[]): void;
  listen(handler: (message: any) => void, failed?: (error: unknown) => void): void;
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

function portOfNode(worker: NodeWorker): Port {
  return {
    post: (message, transfer) => worker.postMessage(message, transfer),
    listen(handler, failed) {
      worker.on("message", handler);
      if (failed) worker.on("error", failed);
    },
    end: () => worker.terminate?.(),
  };
}

function portOfPage(worker: Worker | DedicatedWorkerGlobalScope): Port {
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

/** The worker of this name, whose module lies beside this one: as it is written, or beside the bundle this one is part of. */
export function spawn(name: "keeper" | "task" | "store"): Port {
  const entry = new URL(`./${name}${import.meta.url.endsWith(".ts") ? ".ts" : ".js"}`, import.meta.url);
  return node ? portOfNode(new node.Worker(entry)) : portOfPage(new Worker(entry, { type: "module" }));
}

/** Whoever made this worker. */
export function maker(): Port {
  return node ? portOfNode(node.parentPort!) : portOfPage(globalThis as any);
}

declare interface DedicatedWorkerGlobalScope {
  postMessage(message: unknown, transfer?: Transferable[]): void;
  onmessage: ((event: MessageEvent) => void) | null;
  onerror: ((event: any) => void) | null;
}
