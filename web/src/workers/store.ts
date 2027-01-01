// The worker that has the file the volume is kept in. What is in it is the kernel's (src/files/store.cppm); this
// reads and writes for it until the machine is closed.
import { maker } from "./agent.ts";
import { Kernel } from "../kernel.ts";
import { openKept } from "../kept.ts";
import type { FromStore, ToStore } from "./messages.ts";

const keeper = maker();
const say = (message: FromStore) => keeper.post(message);

const kNotSupported = 7, kNotFound = 9;

async function run({ kernel: share, worker, stack, stackSize, volume, from, capacity }: ToStore) {
  const [kept, room] = await openKept(volume);
  const nothing = () => {};
  const kernel = new Kernel(share, {
    start: nothing, deeper: nothing, spawn: nothing, request: nothing, outside: nothing, secret: nothing, copy: nothing, output: nothing, ended: nothing,
  }, kept);
  kernel.exports._emscripten_wasm_worker_initialize(worker, stack, stackSize);
  const error = kernel.call("page_store_open", Math.min(capacity, room), from);
  if (error) {
    kept.close();
    throw new Error(error === kNotSupported ? `the volume ${volume} is of a later form`
                  : error === kNotFound ? `the volume ${volume} has no snapshot ${from}`
                                        : `${volume} is no volume, or a damaged one (${error})`);
  }
  say({ say: "opened" });
  kernel.exports.page_store_run();
  kept.close();
  say({ say: "closed" });
}

keeper.listen((message: ToStore) =>
  void run(message).catch((error) => say({ say: "opened", error: String(error?.message ?? error) })));
