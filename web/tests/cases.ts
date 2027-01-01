// What the runner has to do, wherever it runs.
import { againFile } from "./again.ts";
import { archive } from "./archive.ts";
import { askedOf, coded, installed, questions, unpacked } from "./images.ts";
import type { End, Machine, MachineOptions, ProgramOptions } from "../src/machine.ts";

type Expect = (held: boolean, what: string) => void;
/** `guest' is the file of guest.c's program; cases that start it by name have it at /bin/guest. */
type Case = (machine: Machine, guest: Uint8Array<ArrayBuffer>, expect: Expect, outside: Outside,
             another: (options?: Partial<MachineOptions>) => Machine) => Promise<void>;
/** A carrier, and the ports behind it that say everything back; and that of a site (serving.ts). */
export interface Outside {
  network: string;
  says: number;
  letters: number;
  site: number;
  /** What names of volumes begin with; and whether whoever has one has it alone. */
  volumes: string;
  alone: boolean;
  /** images.tgz. */
  images: () => Promise<Uint8Array<ArrayBuffer>>;
  /** The page's end of TLS (modules/tls). */
  tls: () => Promise<WebAssembly.Module>;
}

const text = (bytes: Uint8Array) => new TextDecoder().decode(bytes);
/** What begins as an image of openkal does. */
const image = (rest: string) => new TextEncoder().encode(`\x7fELF\x02\x01\x01\x03\0OPENKAL ${rest}`);

async function run(machine: Machine, guest: Uint8Array<ArrayBuffer>, what: string,
                   options: Partial<ProgramOptions> = {}): Promise<End & { output: string }> {
  let output = "";
  const module = await WebAssembly.compile(guest);
  const program = await machine.run({
    module, arguments: ["guest", what], output: (bytes) => void (output += text(bytes)), ...options,
  });
  return { ...(await program.ended), output };
}

/** Starts it by name, with the files a case is about. */
async function runInstalled(machine: Machine, guest: Uint8Array, what: string,
                            files: Record<string, string | Uint8Array> = {}): Promise<End & { output: string }> {
  await machine.putFile("/bin/guest", guest, { executable: true });
  for (const [path, contents] of Object.entries(files))
    await machine.putFile(path, contents, { executable: path.startsWith("/bin/") });
  let output = "";
  const program = await machine.run({
    module: "/bin/guest", arguments: ["guest", what], output: (bytes) => void (output += text(bytes)),
  });
  return { ...(await program.ended), output };
}

const until = async (held: () => boolean, ms = 5000) => {
  for (const end = Date.now() + ms; !held() && Date.now() < end; )
    await new Promise((resolve) => setTimeout(resolve, 5));
  return held();
};

export const cases: Record<string, Case> = {
  "a program writes and ends with its status": async (machine, guest, expect) => {
    const end = await run(machine, guest, "hello");
    expect(end.output === "hello from guest\n", `it wrote ${JSON.stringify(end.output)}`);
    expect(end.status === 7 && !end.terminated, `it ended with ${end.status}: ${end.failure}`);
  },

  "a program reads a file and writes one": async (machine, guest, expect) => {
    await machine.putFile("/work/in.txt", "what is given");
    const end = await run(machine, guest, "file", { directory: "/work" });
    expect(end.status === 0, `status ${end.status}: ${end.failure}`);
    expect(text(await machine.readFile("/work/out.txt")) === "WHAT IS GIVEN", "the file holds it");
    await machine.save(); // which is nothing to do where nothing is kept
  },

  "tasks run over one memory and are waited for": async (machine, guest, expect) => {
    const end = await run(machine, guest, "tasks");
    expect(end.output === "160000\n", `they counted ${end.output}: ${end.failure}`);
  },

  "a task waits at a word until another wakes it": async (machine, guest, expect) => {
    const end = await run(machine, guest, "wait");
    expect(end.output === "1000 0 2\n", `it saw ${end.output}: ${end.failure}`);
  },

  "a program ends though a task of it computes on": async (machine, guest, expect) => {
    const end = await run(machine, guest, "exit");
    expect(end.status === 5 && !end.terminated, `status ${end.status}: ${end.failure}`);
    const next = await run(machine, guest, "hello");
    expect(next.status === 7, "and another runs after it");
  },

  "a program that is started again begins as new": async (machine, guest, expect) => {
    await machine.putFile("/bin/again", await againFile(), { executable: true });
    const once = async () => {
      let output = "";
      const program = await machine.run({ module: "/bin/again", output: (bytes) => void (output += text(bytes)) });
      return `${(await program.ended).status} ${output}`;
    };
    const kNew = "7 first 3141 0 0\n";
    for (let time = 1; time <= 8; ++time) {
      const said = await once();
      expect(said === kNew, `the ${time}th time it says ${said}`);
    }
    const atOnce = await Promise.all(Array.from({ length: 5 }, once));
    expect(atOnce.every((said) => said === kNew), `five at once say ${atOnce}`);
    // Another program in the memory it had, and then it again.
    expect((await run(machine, guest, "hello")).status === 7, "another one runs between");
    expect(await once() === kNew, "and after another one it is as new");
  },

  "a program whose code traps ends, and says why": async (machine, guest, expect) => {
    const end = await run(machine, guest, "trap");
    expect(end.terminated && end.status === 4, `status ${end.status}`);
    expect(/unreachable/i.test(end.failure ?? ""), `it says ${end.failure}`);
  },

  "a program is ended from outside": async (machine, guest, expect) => {
    const terminal = await machine.terminal(80, 24, () => {});
    const program = await machine.run({ module: await WebAssembly.compile(guest), arguments: ["guest", "echo"], terminal });
    program.end();
    const end = await program.ended;
    expect(end.terminated && end.status === 9, `status ${end.status}`);
  },

  "what is typed at a terminal is shown and read by the line": async (machine, guest, expect) => {
    let shown = "";
    const terminal = await machine.terminal(80, 24, (bytes) => void (shown += text(bytes)));
    const program = await machine.run({ module: await WebAssembly.compile(guest), arguments: ["guest", "echo"], terminal });
    terminal.type("onf");
    terminal.type("\x7fe\r");
    expect(await until(() => shown.includes("> one")), `it shows ${JSON.stringify(shown)}`);
    expect(shown === "onf\b \be\r\n> one\r\n", `it shows ${JSON.stringify(shown)}`);
    terminal.type("\x04");
    expect((await program.ended).status === 0, "the end of input ends it");
  },

  "a read of a terminal gives a line at most, and nothing where the end was typed": async (machine, guest, expect) => {
    let shown = "";
    const terminal = await machine.terminal(80, 24, (bytes) => void (shown += text(bytes)));
    terminal.type("a\rb\r\x04c\r");
    const program = await machine.run({ module: await WebAssembly.compile(guest), arguments: ["guest", "echo"], terminal });
    expect((await program.ended).status === 0, "it ends");
    expect(shown === "a\r\nb\r\nc\r\n> a\r\n> b\r\n", `it shows ${JSON.stringify(shown)}`);
  },

  "the interruption typed at a terminal ends its program": async (machine, guest, expect) => {
    const terminal = await machine.terminal(80, 24, () => {});
    const program = await machine.run({ module: await WebAssembly.compile(guest), arguments: ["guest", "echo"], terminal });
    terminal.type("\x03");
    const end = await program.ended;
    expect(end.terminated && end.status === 2, `status ${end.status}`);
  },

  "a program that takes requests over is told of the interruption": async (machine, guest, expect) => {
    let shown = "";
    const terminal = await machine.terminal(80, 24, (bytes) => void (shown += text(bytes)));
    const program = await machine.run(
      { module: await WebAssembly.compile(guest), arguments: ["guest", "asked"], terminal });
    await until(() => shown.includes("ready"));
    terminal.type("\x03");
    const end = await program.ended;
    expect(shown.endsWith("asked\r\n"), `it shows ${JSON.stringify(shown)}`);
    expect(end.terminated && end.status === 2, `status ${end.status}`);
  },

  "a program that computes hears of it as well, in its main thread": async (machine, guest, expect) => {
    let shown = "";
    const terminal = await machine.terminal(80, 24, (bytes) => void (shown += text(bytes)));
    const program = await machine.run(
      { module: await WebAssembly.compile(guest), arguments: ["guest", "hears"], terminal });
    await until(() => shown.includes("1 0\r\n"));
    terminal.type("\x03");
    const end = await program.ended;
    expect(shown.endsWith("heard 1\r\n") && end.status === 3, `it shows ${JSON.stringify(shown)}, status ${end.status}`);
  },

  "a program that is being started is ended by the interruption, and whoever started it is told": async (_, guest, expect, outside, another) => {
    const told: number[] = [];
    const machine = another({ translator: "/bin/okbc", translating: (_, percent) => void told.push(percent) });
    await machine.putFile("/bin/okbc", guest, { executable: true });
    await machine.putFile("/bin/large", image("slowly"), { executable: true });
    let shown = "";
    const terminal = await machine.terminal(80, 24, (bytes) => void (shown += text(bytes)));
    const program = await machine.run({ module: await WebAssembly.compile(guest), arguments: ["guest", "starts-slowly"], terminal });
    await until(() => told.length > 0);
    terminal.type("\x03");
    const end = await program.ended;
    expect(shown.endsWith("0 2 1 1\r\n") && end.status === 5, `it shows ${JSON.stringify(shown)}, status ${end.status}`);
    expect(!told.includes(100), `it did not wait for the translation: ${told}`);
    // The translation goes on, and the next start has it.
    expect((await (await machine.run({ module: "/bin/large", arguments: ["/bin/large", "hello"] })).ended).status === 7, "it runs then");
  },

  "a copy that is being made hears of the interruption": async (machine, guest, expect) => {
    const module = await WebAssembly.compile(guest);
    for (let late = 0; late < 64; late += 4) {
      let shown = "";
      const terminal = await machine.terminal(80, 24, (bytes) => void (shown += text(bytes)));
      const program = await machine.run({ module, arguments: ["guest", "copies"], terminal });
      await until(() => shown.includes("copying"));
      await new Promise((resolve) => setTimeout(resolve, late));
      terminal.type("\x03");
      const end = await program.ended;
      expect(shown.replace("^C\r\n", "").endsWith("0 4\r\n") && end.status === 5, `${late} ms later it shows ${JSON.stringify(shown)}, status ${end.status}`);
    }
  },

  "a program starts another and reads what it writes": async (machine, guest, expect) => {
    const end = await runInstalled(machine, guest, "starts");
    expect(end.output === "it says: hello from /bin/guest\n7 0\n", `${JSON.stringify(end)}`);
  },

  "a script is run by the program it names": async (machine, guest, expect) => {
    const end = await runInstalled(machine, guest, "script", { "/bin/hello": "#!/bin/guest hello\n" });
    expect(end.output === "hello from /bin/guest\n" && end.status === 7, `${JSON.stringify(end)}`);
  },

  "what cannot be started is refused by its reason": async (machine, guest, expect, _, another) => {
    await machine.putFile("/bin/text", "no program");
    const end = await runInstalled(machine, guest, "refusals", { "/bin/garbage": "no program" });
    expect(end.output === "9 6 12 14\n", `${JSON.stringify(end)}`);
    // An image that okbc does not write a module from is a program all the same: a shell would read it as a script.
    const translating = another({ translator: "/bin/okbc" });
    await translating.putFile("/bin/okbc", guest, { executable: true });
    await translating.putFile("/bin/text", "no program");
    const without = await runInstalled(translating, guest, "refusals", { "/bin/garbage": image("not to be") });
    expect(without.output === "9 6 12 7\n", `not translated: ${JSON.stringify(without)}`);
  },

  "a script whose program is not there is refused by that one's name": async (machine, _, expect) => {
    await machine.putFile("/bin/script", "#!/bin/sh\n", { executable: true });
    const said = await machine.run({ module: "/bin/script" }).then(() => "", (error) => String(error.message));
    expect(said === "/bin/script leads to /bin/sh: there is no such file", said);
  },

  "an image is run by its translation, where the user's cache has one": async (machine, guest, expect) => {
    const file = image("and whatever follows");
    const digest = new Uint8Array(await crypto.subtle.digest("SHA-256", file)).toHex();
    await machine.putFile("/bin/image", file, { executable: true });
    const begin = () => machine.run({
      module: "/bin/image", arguments: ["guest", "hello"], variables: { HOME: "/home/one" } });
    let why = "";
    await begin().catch((error) => void (why = error.message));
    expect(why.includes("not translated") && why.includes(digest), `without it: ${why}`);
    await machine.putFile(`/home/one/.cache/okbc/translated/${digest}-wasm32-2`, guest);
    const end = await (await begin()).ended;
    expect(end.status === 7, `with it: ${JSON.stringify(end)}`);
  },

  "a translation that came with the system is used after the user's own, and a broken one is as none": async (machine, guest, expect) => {
    const file = image("installed"), kInstalled = "/usr/lib/okbc/translated", kOwn = "/home/one/.cache/okbc/translated";
    const digest = new Uint8Array(await crypto.subtle.digest("SHA-256", file)).toHex();
    await machine.putFile("/bin/image", file, { executable: true });
    const begin = () => machine.run({ module: "/bin/image", arguments: ["guest", "hello"], variables: { HOME: "/home/one" } })
      .then(async (program) => (await program.ended).status, (error: Error) => error.message);
    const is = async (path: string) => await machine.fileSize(path) !== undefined;
    await machine.putFile(`${kInstalled}/${digest}-wasm32-1`, guest);
    expect(String(await begin()).includes("not translated"), "one of the first translation cannot be stopped, and is none");
    await machine.putFile(`${kInstalled}/${digest}-wasm32-10`, "cut off");
    await machine.putFile(`${kOwn}/${digest}-wasm32-3`, guest.subarray(0, 100));
    expect(String(await begin()).includes("not translated"), "broken ones are none");
    expect(await is(`${kInstalled}/${digest}-wasm32-10`), "what came with the system is left as it is");
    expect(!await is(`${kOwn}/${digest}-wasm32-3`), "the user's own is removed");
    await machine.putFile(`${kInstalled}/${digest}-wasm32-9`, guest);
    const status = await begin();
    expect(status === 7, `${status}`);
  },

  "the programs of a unit end together, one that computes on too": async (machine, guest, expect) => {
    const end = await runInstalled(machine, guest, "unit");
    expect(end.output === "9 1 9 1\n", `${JSON.stringify(end)}`);
  },

  "a unit is held to its memory": async (machine, guest, expect) => {
    const end = await runInstalled(machine, guest, "limit");
    expect(end.output === "9 2\n", `${JSON.stringify(end)}`);
  },

  "a program held to a directory is not led out of it": async (machine, guest, expect) => {
    await machine.putFile("/secret/secret.txt", "not for it");
    await machine.putLink("/given/leads", "/secret");
    const end = await runInstalled(machine, guest, "confine", { "/given/own.txt": "its own" });
    expect(end.output === "/given 1 0 6\n", `${JSON.stringify(end)}`);
  },

  "a program that writes much is heard whole": async (machine, guest, expect) => {
    let size = 0;
    const end = await run(machine, guest, "much", { output: (bytes) => void (size += bytes.length) });
    expect(end.status === 0 && size === 16 << 20, `${size} bytes, status ${end.status}: ${end.failure}`);
  },

  "what is sent out of the page comes back whole, and in order": async (machine, guest, expect, { says }) => {
    const end = await run(machine, guest, "outside", { variables: { PORT: `${says}` } });
    expect(end.output === "0 8388608 0\n", JSON.stringify(end));
  },

  "a connection nobody takes outside is refused as such": async (machine, guest, expect) => {
    const end = await run(machine, guest, "outside", { variables: { PORT: "1" } });
    expect(end.output === "9 0 0\n", JSON.stringify(end));
  },

  "where nobody carries, the page is its programs' network": async (_machine, guest, expect, { site }, another) => {
    const machine = another({ network: undefined, page: { instead: { "http://a.site.example/": `http://127.0.0.1:${site}/` } } });
    const fetches = (host: string) => run(machine, guest, "fetches", { arguments: ["guest", "fetches", host] });
    const end = await fetches("a.site.example");
    expect(end.status === 0, `status ${end.status}: ${end.failure} ${end.output}`);
    const [found, head = "", body] = end.output.split(/\n(HTTP[^]*?)\r\n\r\n/);
    expect(found === "0 1 198.18", `its name has an address of the page's: ${found}`);
    expect(/^HTTP\/1\.1 200 OK\r\n/.test(head) && /content-type: text\/plain/.test(head), head);
    expect(body === "/letters.txt for guest\n", `${JSON.stringify(body)}`);
    // A name without a dot is nobody's.
    const nobody = await fetches("site");
    expect(nobody.status === 2 && nobody.output === "3 0 no address\n", JSON.stringify(nobody));
  },

  "a page that may not read a site says so, and how it could": async (_machine, guest, expect, { site }, another) => {
    const machine = another({ network: undefined, page: {
      instead: { "http://closed.example/letters.txt": `http://127.0.0.1:${site}/closed.txt` }, advice: "Ask somebody to carry.",
    } });
    const end = await run(machine, guest, "fetches", { arguments: ["guest", "fetches", "closed.example"] });
    // Only a browser keeps a page from it.
    const isKept = "document" in globalThis;
    expect(end.status === 0 && end.output.includes(isKept ? " 502 " : " 200 "), end.output);
    if (isKept)
      for (const said of ["http://closed.example/letters.txt", "x-of", "Ask somebody to carry."])
        expect(end.output.includes(said), `it says ${said}: ${end.output}`);
  },

  "programs trust the page beside whom they trust": async (_machine, guest, expect, { tls }, another) => {
    const machine = another({ network: undefined, page: { tls: await tls() } }), all = "/run/openkal-web/certificates.pem";
    await machine.putFile("/etc/ssl/cert.pem", "those of the system");
    await machine.putFile("/home/own.pem", "one's own\n");
    const variable = (name: string, variables?: Record<string, string>) =>
      run(machine, guest, "variable", { arguments: ["guest", "variable", name], variables });
    const isCertificate = /^-----BEGIN CERTIFICATE-----\n[^-]+-----END CERTIFICATE-----\n$/;
    for (const [before, variables] of [["those of the system\n"], ["one's own\n", { SSL_CERT_FILE: "/home/own.pem" }]] as const) {
      const end = await variable("SSL_CERT_FILE", variables);
      expect(end.output === all, `it is named to a program: ${JSON.stringify(end)}`);
      const held = text(await machine.readFile(all));
      expect(held.startsWith(before) && isCertificate.test(held.slice(before.length)), held);
    }
    expect((await variable("GIT_SSL_CAINFO")).output === all, "git reads it as well");
    const own = await variable("GIT_SSL_CAINFO", { GIT_SSL_CAINFO: "/home/own.pem" });
    expect(own.output === "/home/own.pem", `what a person set for a program stays: ${own.output}`);
  },

  "the network is another one from a moment on": async (_machine, guest, expect, { site, says, network }, another) => {
    const machine = another({ network: undefined, page: { instead: { "http://a.site.example/": `http://127.0.0.1:${site}/` } } });
    const fetches = async () => (await run(machine, guest, "fetches", { arguments: ["guest", "fetches", "a.site.example"] })).output;
    const goesOut = async () => (await run(machine, guest, "outside", { variables: { PORT: `${says}` } })).output.startsWith("0 ");
    expect((await fetches()).includes("for guest"), "the page is its programs' network");
    expect(!await goesOut(), "nobody carries to another machine");
    await machine.changeNetwork(network);
    expect(await goesOut(), "now somebody does");
    const refused = await machine.changeNetwork(`ws://127.0.0.1:${says}/`).then(() => "", String);
    expect(refused.includes("nobody carries"), refused);
    expect(await goesOut(), "and where another is not there, still does");
    await machine.changeNetwork();
    expect((await fetches()).includes("for guest") && !await goesOut(), "the page is it again");
  },

  "a datagram goes out of the page, and one comes back": async (machine, guest, expect, { letters }) => {
    const end = await run(machine, guest, "letter", { variables: { PORT: `${letters}` } });
    expect(end.output === "0 6 letter\n", JSON.stringify(end));
  },

  "what is kept is there in the next machine": async (_, guest, expect, outside, another) => {
    const options = { volume: `${outside.volumes}kept-${Date.now()}` };
    const first = another(options);
    await first.putFile("/work/in.txt", "letters");
    const module = await WebAssembly.compile(guest);
    const program = await first.run({ module, arguments: ["guest", "file"], directory: "/work" });
    expect((await program.ended).status === 0, "it wrote its file");
    await first.close();
    const second = another(options);
    await second.opened();
    expect(text(await second.readFile("/work/out.txt")) === "LETTERS", "it is there");
    // A machine that is taken away without a word leaves what was saved.
    await second.putFile("/saved", "before");
    await second.save();
    await second.putFile("/saved", "after");
    second.abandon();
    const third = another(options);
    const found = text(await third.readFile("/saved"));
    expect(found === "before" || found === "after", `it found ${found}`);
    await third.close();
  },

  "the files are gone back to as they were": async (_, guest, expect, outside, another) => {
    const options = { volume: `${outside.volumes}back-${Date.now()}` };
    const refused = (what: Promise<unknown>) => what.then(() => "", (error) => String(error.message));
    const first = another(options);
    await first.putFile("/work/in.txt", "letters");
    await first.takeSnapshot("before the change");
    expect((await refused(first.takeSnapshot("before the change"))).includes("there already"), "a name is taken once");
    const module = await WebAssembly.compile(guest);
    const program = await first.run({ module, arguments: ["guest", "file"], directory: "/work" });
    expect((await program.ended).status === 0, "it wrote its file");
    await first.takeSnapshot("after it");
    await first.close();
    const second = another({ ...options, from: "before the change" });
    await second.opened();
    expect(await second.fileSize("/work/out.txt") === undefined, "what was written since is not there");
    expect(text(await second.readFile("/work/in.txt")) === "letters", "and what was is");
    const names = (await second.snapshots()).map(({ name }) => name).join();
    expect(names === "before the change,after it", names);
    second.abandon();
    // It is the volume from then on, and what it was before is gone back to as well.
    const third = another(options);
    expect(await third.fileSize("/work/out.txt") === undefined, "it stays as it was");
    await third.removeSnapshot("before the change");
    await third.close();
    const fourth = another({ ...options, from: "after it" });
    expect(text(await fourth.readFile("/work/out.txt")) === "LETTERS", "the later one is there");
    const [only, ...others] = await fourth.snapshots();
    expect(!others.length && Math.abs(Date.now() - only.taken) < 60_000, "one is left, with its time");
    await fourth.close();
    expect((await refused(another({ ...options, from: "nowhere" }).opened())).includes("no snapshot nowhere"), "one that is not");
  },

  "a volume that is open is not opened twice": async (_, guest, expect, outside, another) => {
    if (!outside.alone) return;
    const options = { volume: `${outside.volumes}twice-${Date.now()}` };
    const first = another(options);
    await first.opened();
    let why = "";
    await another(options).opened().catch((error) => void (why = error.message));
    expect(why.includes("open in another page"), why);
    await first.close();
  },

  "files larger than the memory for them are written and read": async (_, guest, expect, outside, another) => {
    const options = { volume: `${outside.volumes}large-${Date.now()}`, files: 16 << 20 };
    const machine = another(options);
    const end = await run(machine, guest, "large");
    expect(end.output === "96 0\n", JSON.stringify(end));
    await machine.close();
    const again = another(options);
    const read = await run(again, guest, "large-again");
    expect(read.output === "96 0\n", JSON.stringify(read));
    // The page puts one as well, some at a time.
    const kPieces = 24, kPiece = (1 << 20) + 7;
    await again.putFile("/pieces", (async function* () {
      for (let index = 0; index < kPieces; ++index) yield new Uint8Array(kPiece).fill(index);
    })());
    const back = await again.readFile("/pieces");
    expect(back.length === kPieces * kPiece && back.every((byte, at) => byte === Math.floor(at / kPiece)), "the pieces are in order");
    await again.close();
  },

  "files put in place by renaming are whole, whenever the machine is taken away": async (_, guest, expect, outside, another) => {
    const options = { volume: `${outside.volumes}churn-${Date.now()}`, files: 32 << 20 };
    const module = await WebAssembly.compile(guest);
    for (const ms of [30, 90, 160, 240]) {
      const machine = another(options);
      await machine.opened();
      void machine.run({ module, arguments: ["guest", "churn"] });
      const isThere = () => machine.readFile("/f1").then(() => true, () => false);
      for (const late = Date.now() + 5000; !(await isThere()) && Date.now() < late; );
      const begin = Date.now();
      while (Date.now() - begin < ms) await machine.save();
      machine.abandon();
      const after = another(options);
      const end = await run(after, guest, "churned");
      expect(/^[1-8] 0\n$/.test(end.output), `after ${ms} ms: ${JSON.stringify(end)}`);
      await after.close();
    }
  },

  "a program reads what the page writes to it, until there is no more": async (machine, guest, expect) => {
    let output = "";
    const module = await WebAssembly.compile(guest);
    const program = await machine.run({
      module, arguments: ["guest", "echo"], input: true, output: (bytes) => void (output += text(bytes)) });
    program.write("one");
    await until(() => output === "> one");
    program.write("two");
    program.endInput();
    const end = await program.ended;
    expect(end.status === 0 && output === "> one> two", `status ${end.status}: ${JSON.stringify(output)}`);
  },

  "a call that has no more stack is carried on by another worker": async (machine, guest, expect) => {
    const end = await run(machine, guest, "deep");
    expect(end.output === "3000 250\n", JSON.stringify(end));
  },

  "a program ends, by itself and by a trap, in a call that was carried on": async (machine, guest, expect) => {
    const end = await run(machine, guest, "deep-end");
    expect(end.status === 6 && !end.terminated, JSON.stringify(end));
    const trapped = await run(machine, guest, "deep-trap");
    expect(trapped.terminated && trapped.status === 4, JSON.stringify(trapped));
    const after = await run(machine, guest, "hello");
    expect(after.status === 7, "the machine goes on");
  },

  "an okb is started by its image, and the one it is named after": async (machine, guest, expect) => {
    const bytes = (what: string) => new TextEncoder().encode(what);
    const digest = async (what: Uint8Array<ArrayBuffer>) =>
      new Uint8Array(await crypto.subtle.digest("SHA-256", what)).toHex();
    const one = image("of one"), tool = image("of the tool");
    const members = {
      "okb.json": bytes(JSON.stringify({
        okb: 2, entry: "one.oke", architectures: { aarch64: { dir: "aarch64" } },
        files: { "aarch64/one.oke": { sha256: await digest(one) }, "aarch64/tool.oke": { sha256: await digest(tool) } },
      })),
      "aarch64/one.oke": one, "aarch64/tool.oke": tool,
    };
    await machine.putFile("/bin/one", await archive(members), { executable: true });
    await machine.putFile("/bin/tool.okb", await archive(members, true), { executable: true });
    await machine.putFile(`/cache/${await digest(tool)}-wasm32-2`, guest);
    const begin = (module: string) => machine.run({ module, arguments: [module, "hello"], variables: { OKBC_CACHE: "/cache" } });
    let why = "";
    await begin("/bin/one").catch((error) => void (why = error.message));
    expect(why.includes("aarch64/one.oke is not translated") && why.includes(await digest(one)), why);
    const end = await (await begin("/bin/tool.okb")).ended;
    expect(end.status === 7, JSON.stringify(end));
  },

  "a translation in an okb is run where who made it is trusted": async (_, guest, expect, outside, another) => {
    const pair = await crypto.subtle.generateKey("Ed25519", true, ["sign", "verify"]) as CryptoKeyPair;
    const key = new Uint8Array(await crypto.subtle.exportKey("raw", pair.publicKey));
    const one = image("of one");
    const digest = async (what: Uint8Array<ArrayBuffer>) =>
      new Uint8Array(await crypto.subtle.digest("SHA-256", what)).toHex();
    const said = new TextEncoder().encode(JSON.stringify({
      okb: 2, entry: "one.oke", architectures: { aarch64: {} },
      files: {
        "aarch64/one.oke": { sha256: await digest(one) },
        "wasm32/one.oke.wasm": { sha256: await digest(guest), of: "aarch64/one.oke", by: "okbc 0.1.0" },
      },
    }));
    const seal = new Uint8Array([...key, ...new Uint8Array(await crypto.subtle.sign("Ed25519", pair.privateKey, said))]);
    const file = await archive({
      "okb.json": said, "okb.sig": seal, "aarch64/one.oke": one, "wasm32/one.oke.wasm": guest }, true);
    for (const [trusted, runs] of [[[key.toHex()], true], [["00".repeat(32)], false], [[], false]] as const) {
      const machine = another({ trusted: [...trusted] });
      await machine.putFile("/bin/one", file, { executable: true });
      const status = await machine.run({ module: "/bin/one", arguments: ["one", "hello"] })
        .then(async (program) => (await program.ended).status, () => -1);
      expect(status === (runs ? 7 : -1), `with ${trusted.length} keys: ${status}`);
    }
  },

  "an image is translated as it is first started, once": async (_, guest, expect, outside, another) => {
    const machine = another({ translator: "/bin/okbc" });
    await machine.putFile("/bin/okbc", guest, { executable: true });
    await machine.putFile("/bin/image", image("or so"), { executable: true });
    const begin = (module: string) => machine.run({ module, arguments: ["guest", "hello"], variables: { OKBC_CACHE: "/cache" } })
      .then(async (program) => (await program.ended).status, (error: Error) => error.message);
    const both = await Promise.all([begin("/bin/image"), begin("/bin/image")]);
    expect(both.join() === "7,7", both.join());
    const digest = new Uint8Array(await crypto.subtle.digest("SHA-256", image("or so"))).toHex();
    expect((await machine.readFile(`/cache/${digest}-wasm32-2`)).length === guest.length, "it is kept");
    expect(await machine.readFile(`/cache/${digest}-wasm32-2.image`).then(() => false, () => true), "nothing else is");
    await machine.putFile("/bin/other", image("not to be"), { executable: true });
    const why = String(await begin("/bin/other"));
    expect(why.includes("could not be translated: this one is not to be translated"), why);
    const told: string[] = [];
    const telling = another({ translator: "/bin/okbc", translating: (name, percent) => void told.push(`${name} ${percent}`) });
    await telling.putFile("/bin/okbc", guest, { executable: true });
    await telling.putFile("/bin/large", image("slowly"), { executable: true });
    await (await telling.run({ module: "/bin/large", arguments: ["/bin/large", "hello"] })).ended;
    expect(told.join() === "large 40,large 100", `how far it is: ${told}`);
  },

  "programs share what an engine has to reserve for memories": async (_, guest, expect, outside, another) => {
    // As WebKit had on a phone. The kernel takes an eighth, and each program what the smallest has, or a quarter of what is left.
    const machine = another({ reserve: 2 ** 30, memory: 2 ** 28 });
    expect(await machine.opened() === 96 * 2 ** 20, "files have three quarters of the kernel's part");
    const told = (await run(machine, guest, "share")).output;
    expect(told === "0 3 896 512\n", `what there is for all, and is left beside one that asks, is ${told}`);
    const end = await run(machine, guest, "memory");
    expect(Number(end.output) >= 336 && Number(end.output) < 384, `the first has ${end.output}`);
    const both = await Promise.all([run(machine, guest, "memory"), run(machine, guest, "memory")]);
    expect(both.every(({ output }) => output === end.output), `two at once have ${both.map(({ output }) => output)}`);
    const module = await WebAssembly.compile(guest);
    const held = await Promise.all([0, 1].map(() => machine.run({ module, arguments: ["guest", "wait-for-ever"] })));
    const refused = await run(machine, guest, "hello").catch(String);
    expect(String(refused).includes("there is no memory"), `a third at once: ${JSON.stringify(refused)}`);
    for (const program of held) program.end();
    await Promise.all(held.map(({ ended }) => ended));
    for (let times = 0; times < 6; ++times)
      expect((await run(machine, guest, "hello")).status === 7, `the ${times + 1}th after them`);
  },

  "programs that need little run many at a time where there is little": async (_, guest, expect, outside, another) => {
    const machine = another({ reserve: 2 ** 30, least: 2 ** 25 }), module = await WebAssembly.compile(guest);
    const held = await Promise.all(Array.from({ length: 8 }, () => machine.run({ module, arguments: ["guest", "wait-for-ever"] })));
    for (const program of held) program.end();
    for (const { ended } of held) expect((await ended).terminated, "each of eight was begun, and is ended");
  },

  "a program begins in a copy of another's memory, and holds what that one holds": async (machine, guest, expect) => {
    const end = await run(machine, guest, "copy");
    expect(end.output === "0 4five 0 0 005\n", JSON.stringify(end));
  },

  "a secret is kept by whoever the page has for it": async (machine, guest, expect, _, another) => {
    const without = await run(machine, guest, "secret");
    expect(without.output === "9\n", `without a store: ${JSON.stringify(without)}`);
    const kept = new Map<string, Uint8Array>();
    const secrets: MachineOptions["secrets"] = {
      get: async (service, account) => kept.get(`${service} ${account}`),
      put: async (service, account, secret) => void kept.set(`${service} ${account}`, secret.slice()),
      remove: async (service, account) => kept.delete(`${service} ${account}`),
    };
    const first = await run(another({ secrets }), guest, "secret");
    expect(first.output === "0 -9 0 4hu 0 9 1 0\n", `the first time: ${JSON.stringify(first)}`);
    const second = await run(another({ secrets }), guest, "secret");
    expect(second.output === "0 4kept 0 4hu 0 9 1 0\n", `the second time: ${JSON.stringify(second)}`);
    const locked = await run(another({ secrets: { ...secrets, get: () => Promise.reject(new Error("locked")) } }), guest, "secret");
    expect(locked.output === "0 -2 0 -2 0 9 1 0\n", `locked: ${JSON.stringify(locked)}`);
  },

  "what several workers write is shown in the order it was written in": async (machine, guest, expect) => {
    const end = await run(machine, guest, "deep-says");
    const all = Array.from({ length: 50 }, (_, at) => `${500 - at * 10} `).join("");
    expect(end.output === all, end.output);
  },

  "a name is started as its launch record says": async (machine, guest, expect) => {
    // The runner beside it is a program of Linux, which is not read here.
    await machine.putFile("/opt/bin/okrun", "\x7fELF\x02\x01\x01\0 of Linux", { executable: true });
    await machine.putLink("/opt/bin/tool", "okrun");
    await machine.putFile("/opt/bin/tool.okrun", "# the tool\nimage ../lib/${arch}/tool.oke\narg hello\nprepend PATH=/opt/bin\n");
    await machine.putFile("/opt/lib/aarch64/tool.oke", guest, { executable: true });
    await machine.putLink("/bin/tool", "/opt/bin/tool");
    let output = "";
    const program = await machine.run({ module: "/bin/tool", arguments: ["tool"], output: (bytes) => void (output += text(bytes)) });
    expect((await program.ended).status === 7 && output === "hello from tool\n", output);
    let why = "";
    await machine.run({ module: "/opt/bin/okrun" }).catch((error) => void (why = error.message));
    expect(why.includes("a program of another system"), why);
    for (const line of ["sandbox yes", "image ../lib/aarch64/other.oke"]) {
      await machine.putFile("/opt/bin/tool.okrun", `image ../lib/aarch64/tool.oke\n${line}\n`);
      await machine.run({ module: "/bin/tool" }).then(() => (why = "begun"), (error) => void (why = error.message));
      expect(why === "/bin/tool leads to /opt/bin/tool.okrun: it is no program, or not one that can be started", why);
    }
  },

  "code that a program writes as it runs is translated where the program goes to it": async (_, guest, expect, outside, another) => {
    const files = await unpacked(await outside.images());
    const ran = async (machine: Machine) => {
      await installed(machine, files);
      let output = "";
      const hears = (bytes: Uint8Array) => void (output += text(bytes));
      const program = await machine.run({ module: "/code/program.wasm", arguments: ["program"], output: hears, errors: hears });
      return { ...(await program.ended), output };
    };
    const machine = another({ translator: "/bin/okbc" });
    await machine.putFile("/bin/okbc", guest, { executable: true });
    const end = await ran(machine), sorted = (said: string) => said.split("\n").sort().join("\n"); // a copy of the program says something too
    expect(end.status === 0 && sorted(end.output) === sorted(coded), JSON.stringify(end));
    for (const name of [".okbc-1", ".okbc-1.wasm", ".okbc-2"]) expect(await machine.fileSize(`/tmp/${name}`) === undefined, `${name} is gone`);
    const without = await ran(another());
    expect(without.status === 5 && without.output === "no memory 0\n", `where nobody translates it: ${JSON.stringify(without)}`);
  },

  ...Object.fromEntries(Object.entries(questions).map(([name, all]): [string, Case] => [name, async (_, guest, expect, outside, another) => {
    const machine = another({ lenient: true }); // one of them names addresses, which is not provided here
    await installed(machine, await unpacked(await outside.images()));
    for (const each of all) {
      const wrong = await askedOf(machine, each);
      expect(!wrong, wrong!);
    }
  }])),
};
