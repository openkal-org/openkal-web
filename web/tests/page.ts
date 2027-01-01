// The cases, in a page. What each came to is sent to whoever served it as it ends, and `null' after the last.
import { isolated } from "../src/isolate.ts";
import { Machine, type MachineOptions } from "../src/machine.ts";
import { cases, type Outside } from "./cases.ts";
import { guestFile } from "./guest.ts";

interface Outcome {
  name: string;
  ms: number;
  failure?: string;
}

const fetched = async (name: string) => new Uint8Array(await (await fetch(name)).arrayBuffer());

const say = (what: Outcome | null) => fetch("outcomes", { method: "POST", body: JSON.stringify(what) });

/** A page whose server says nothing of isolation has it all the same, and a machine in it runs a program. */
async function alone() {
  const name = "a page that its server does not isolate isolates itself", before = performance.now();
  let failure = await isolated("isolating.js") ? undefined : "it is not isolated";
  if (!failure) {
    const machine = new Machine({ kernel: await WebAssembly.compile(await fetched("kernel.wasm")), memory: 2 ** 26 });
    const program = await machine.run({ module: await WebAssembly.compile(await guestFile(await fetched("guest.wasm"))), arguments: ["guest", "hello"] });
    const { status } = await program.ended;
    if (status !== 7) failure = `the program ended with ${status}`;
    machine.abandon();
  }
  await say({ name, ms: performance.now() - before, failure });
}

async function outcomes() {
  if (!crossOriginIsolated) return say({ name: "the page is isolated", ms: 0, failure: "it is not" });
  const kernel = await WebAssembly.compile(await fetched("kernel.wasm"));
  const guest = await guestFile(await fetched("guest.wasm"));
  const outside = { ...about.outside, images: () => fetched("images.tgz"),
    tls: async () => WebAssembly.compile(await fetched("tls.wasm")) };
  // `?2/4': the second of four pages that share the cases. Behind `#' it would be the same page to a browser.
  const [part, parts] = location.search ? location.search.slice(1).split("/").map(Number) : [1, 1];
  for (const [name, body] of Object.entries(cases).filter((_, at) => at % parts === part - 1)) {
    const machines: Machine[] = [];
    // Many machines in one page: what each had comes back to the engine when that pleases.
    const another = (options: Partial<MachineOptions> = {}) => {
      const machine = new Machine({ kernel, memory: 2 ** 26, network: outside.network, ...options });
      machines.push(machine);
      return machine;
    };
    const outcome: Outcome = { name, ms: 0 };
    const before = performance.now();
    const late = new Promise<never>((_, reject) => setTimeout(() => reject(new Error("no end")), 20_000));
    try {
      await Promise.race([late, body(another(), guest, (held, what) => {
        if (!held) throw new Error(what);
      }, outside, another)]);
    } catch (error) {
      outcome.failure = String(error);
    }
    outcome.ms = performance.now() - before;
    for (const machine of machines) machine.abandon();
    await say(outcome);
  }
}

// A translated program in place of the cases: what it writes to its terminal, and how it ends.
async function programRun([name, ...given]: string[]) {
  const { network } = about.outside;
  const machine = new Machine({ kernel: await WebAssembly.compile(await fetched("kernel.wasm")), lenient: true, network,
    volume: `program-${Date.now()}`, noted: (text) => void (shown += `(not begun: ${text})\r\n`) });
  let shown = "";
  const decoder = new TextDecoder();
  const terminal = await machine.terminal(100, 30, (bytes) => void (shown += decoder.decode(bytes, { stream: true })));
  await machine.putFile(`/bin/${name}`, await fetched("program.wasm"), { executable: true });
  const before = performance.now();
  const program = await machine.run({ module: `/bin/${name}`, arguments: [name, ...given], directory: "/work", terminal,
    variables: { PATH: "/bin", HOME: "/home" } });
  const end = await program.ended;
  const ms = performance.now() - before;
  return say({ name: shown, ms, failure: `status ${end.status}${end.terminated ? ", terminated" : ""} ${end.failure ?? ""}` });
}

const about: { outside: Outside; program?: string[] } = await (await fetch("about.json")).json();
await (about.program ? programRun(about.program) : location.search === "?alone" ? alone() : outcomes())
  .catch((error) => say({ name: "the page", ms: 0, failure: String(error) }));
await say(null);
