// The runner, with a program written by hand (guest.c). Run by Node; the same cases run in a page
// (page.html).
import { after, test } from "node:test";
import assert from "node:assert/strict";
import { mkdtemp, readFile, rm } from "node:fs/promises";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { Host } from "../src/host.ts";
import { Machine, type MachineOptions } from "../src/machine.ts";
import type { Kernel } from "../src/kernel.ts";
import { type Engine, kLarge, kUnit, Memories, NoMemory } from "../src/memories.ts";
import { Network } from "../src/network.ts";
import { guestFile } from "./guest.ts";
import { echoes, serving, withNetwork, type Serving } from "./serving.ts";
import { cases } from "./cases.ts";

const kernel = await WebAssembly.compile(await readFile(process.env.KERNEL!));
const guest = await guestFile(await readFile(process.env.GUEST!));
const served = await serving(...withNetwork);
const echoing = await echoes();
const directory = await mkdtemp(join(tmpdir(), "openkal-web-"));
const outside = { network: served.network, ...echoing.ports, volumes: `${directory}/`, alone: false };
after(async () => {
  served.close();
  echoing.close();
  await rm(directory, { recursive: true, force: true });
});

test("the kernel has every function it asks its port for", () => {
  // The linker leaves what nobody defines to the page, as it has to for what the page does give.
  const lacks = WebAssembly.Module.imports(kernel).filter(({ module, name }) => module === "env" && name.startsWith("_Z"));
  assert.deepEqual(lacks, []);
});

for (const [name, body] of Object.entries(cases))
  test(name, { timeout: 20_000 }, async () => {
    const machines: Machine[] = [];
    const another = (options: Partial<MachineOptions> = {}) => {
      const machine = new Machine({ kernel, network: outside.network, ...options });
      machines.push(machine);
      return machine;
    };
    try {
      await body(another(), guest, (held, what) => assert.ok(held, what), outside, another);
    } finally {
      for (const machine of machines) machine.abandon();
    }
  });

test("the kernel's memory has its size from the beginning, and each memory a number", async () => {
  // Why it must not grow is said in memories.ts; what happens where it does is seen in one page of eight.
  const memories = new Memories(2 ** 28, undefined, () => {}), own = await memories.kernels(2 ** 28);
  assert.equal(own.buffer.byteLength, memories.largest(own));
  const [one, other] = [await memories.make(65536, 2 ** 29, kLarge), await memories.make(65536, 2 ** 29, kLarge)];
  assert.equal(new Set([own, one, other].map((memory) => memories.numberOf(memory))).size, 3);
});

/** An engine whose memories share a range, as WebKit's: what nobody has any more is free once a memory is refused. */
class Range implements Engine {
  readonly all: number;
  taken = 0;
  garbage = 0;
  constructor(bytes: number) {
    this.all = bytes / kUnit;
  }
  hold(units: number) {
    if (this.taken + units > this.all) return undefined;
    this.taken += units;
    return { letGo: () => void (this.taken -= units) };
  }
  memory(initial: number, most: number) {
    if (this.taken + most > this.all) this.taken -= this.garbage, this.garbage = 0;
    if (this.taken + most > this.all) return undefined;
    this.taken += most;
    return new WebAssembly.Memory({ initial, maximum: most, shared: true });
  }
}
const kMiB = 2 ** 20;
/** How much programs take until one is refused. */
const takenBy = async (memories: Memories) => {
  for (let taken = 0; ; ) {
    const memory = await memories.make(kUnit, 2 ** 32, kLarge).catch((error) => assert.ok(error instanceof NoMemory));
    if (!memory) return taken;
    taken += memories.largest(memory);
  }
};

test("where memories share a range, a part of it is left to the engine", async () => {
  const range = new Range(1920 * kMiB), memories = new Memories(128 * kMiB, undefined, () => {}, range);
  const taken = (await memories.kernels(2 ** 30)).buffer.byteLength + await takenBy(memories);
  assert.ok(taken > 1920 * kMiB * 0.75 && taken <= 1920 * kMiB * 0.875, `${taken / kMiB} MiB`);
});

test("a machine has what the ones before it had, though the engine was not asked for it yet", async () => {
  const range = new Range(1920 * kMiB);
  for (const rest of [0, 64, 300]) {
    const begun = Date.now(), before = range.taken;
    range.garbage = range.taken = range.all - rest * 16;
    const memories = new Memories(128 * kMiB, undefined, () => {}, range);
    const kernel = await memories.kernels(2 ** 30), taken = kernel.buffer.byteLength + await takenBy(memories);
    assert.ok(Date.now() - begun < 9000, `${Date.now() - begun} ms`);
    assert.ok(taken > 1920 * kMiB * 0.7, `${taken / kMiB} of 1920 MiB where ${rest} were left, ${before}`);
    range.taken = range.garbage = 0;
  }
});

test("whoever has the page runs a program in a terminal of its own, and keeps its secrets", { timeout: 20_000 }, async () => {
  /** What the program says where it was started from, and how that ended; `meanwhile' is told each line. */
  const runs = async (what: string, meanwhile: (line: string, own: Serving) => void = () => {}, entered?: string) => {
    const own = await serving("--secrets", "--run", "/bin/guest", "--run", what, "--set", "HOME=/home");
    const lines: string[] = [];
    own.said((line) => {
      lines.push(line);
      meanwhile(line, own);
    });
    const host = new Host(own.network.replace(/network$/, "host"));
    const machine = new Machine({ kernel, secrets: host.secrets });
    await machine.putFile("/bin/guest", guest, { executable: true });
    await machine.putDirectory("/home");
    host.serve(machine);
    if (entered) own.enter(entered);
    try {
      return { status: await own.ended, lines };
    } finally {
      host.close();
      machine.abandon();
    }
  };
  const hello = await runs("hello");
  assert.deepEqual(hello, { status: 7, lines: ["hello from /bin/guest"] });
  const echo = await runs("echo", (line, own) => void (line.startsWith("> one") && own.enter("\x04")), "one");
  // The last is what was entered behind the end.
  assert.deepEqual(echo, { status: 0, lines: ["one", "> one", ""] });
  const secret = await runs("secret");
  assert.deepEqual(secret.lines, ["0 -9 0 4hu 0 9 1 0"]);
  // Sockets are lost in the midst of it, as an app's are that was suspended; each byte comes once.
  let renewals = 0, size = 0;
  const much = await runs("counts", (line, own) => {
    size += line.length;
    if (Number(line.split(" ")[0]) % 20000 === 10000 && renewals < 4) setTimeout(own.renew, 1), ++renewals;
  });
  assert.equal(much.status, 0);
  assert.ok(renewals >= 3, `${renewals}`);
  assert.equal(much.lines.length, 100000);
  assert.equal(much.lines.findIndex((line, at) => line !== `${at} of 100000`), -1);
});

// random.c harms itself often enough; what is looked for is whether anybody else notices.
test("whatever a program calls with, the others go on", { timeout: 60_000 }, async () => {
  const module = await WebAssembly.compile(await guestFile(await readFile(process.env.RANDOM_GUEST!)));
  const hello = await WebAssembly.compile(guest);
  const within = <T>(ms: number, what: Promise<T>) =>
    Promise.race([what, new Promise<undefined>((late) => setTimeout(late, ms, undefined))]);
  const some = async (which: number) => {
    const machine = new Machine({ kernel, lenient: true });
    try {
      for (let begin = which; begin <= 80; begin += 4) {
        const program = await machine.run({ module, arguments: ["guest", `${begin}`, "2000"], directory: "/work" });
        // It may have asked to wait for something that never comes.
        if (!await within(300, program.ended)) program.end();
        const end = await within(5000, program.ended.then(() => machine.run({ module: hello, arguments: ["guest", "hello"] }))
          .then(({ ended }) => ended));
        assert.equal(end?.status, 7, `after ${begin}: ${JSON.stringify(end)}`);
      }
    } finally {
      machine.abandon();
    }
  };
  await Promise.all([1, 2, 3, 4].map(some));
});

// The server is one of its own here, since the others are at their network meanwhile.
test("a connection asked for as the carrier goes is refused", { timeout: 20_000 }, async (context) => {
  context.mock.timers.enable({ apis: ["setTimeout"] });  // it does not try again
  const said: string[] = [];
  const notes = (what: string) => (...given: number[]) => void said.push([what, ...given.slice(0, 2)].join(" "));
  const exports = {
    page_take: () => 0, page_network: notes("network"), page_way: () => 1, page_way_opened: notes("opened"),
    page_way_finished: notes("finished"), page_way_end: notes("over"),
  };
  const gone = Promise.withResolvers<void>();
  const network = new Network({ exports } as unknown as Kernel, "ws://127.0.0.1:1/", () => {}, gone.resolve);
  await gone.promise;
  network.stirred(7);
  assert.deepEqual(said, ["network 1", "network 0", "opened 7 3", "finished 7", "over 7"]);
});

test("the network comes back when its carrier does", { timeout: 20_000 }, async () => {
  const own = await serving(...withNetwork);
  const noted: string[] = [];
  const machine = new Machine({ kernel, network: own.network, noted: (text) => void noted.push(text) });
  const sends = async () => {
    let output = "";
    const program = await machine.run({
      module: await WebAssembly.compile(guest), arguments: ["guest", "outside"],
      variables: { PORT: `${outside.says}` }, output: (bytes) => void (output += new TextDecoder().decode(bytes)),
    });
    await program.ended;
    return output;
  };
  try {
    const whole = await sends();
    assert.match(whole, /^0 [1-9]\d+ 0\n$/);
    // One that is under way ends, whatever it got.
    const cut = sends();
    own.renew();
    await cut;
    let again = "";
    for (let tries = 0; again !== whole && tries < 50; ++tries) {
      await new Promise((resolve) => setTimeout(resolve, 100));
      again = await sends();
    }
    assert.equal(again, whole);
    assert.deepEqual(noted, ["the network is away: nobody carries to it"]);
  } finally {
    machine.abandon();
    own.close();
  }
});
