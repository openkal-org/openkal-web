// What openkal-image's examples/images/run.sh asks of a runner, asked of the page: images that are opened, shared, held, walked
// and ended, each translated by okbc by itself. images.tgz has them: those that examples/images/build.sh of openkal-image
// 0.10.10 makes for aarch64, linked with `--eh-frame-hdr', and under translated/ what okbc makes of them, by its names. Under
// code/ is the program of okbc's tests/e2e/data/written, and what okbc makes of the code that it writes, by where that is entered and the
// sum of its bytes: guest.c gives it in place of okbc. code.ts makes it, and is asked again where a page gives programs other memory.
import type { Machine } from "../src/machine.ts";

export type Files = Record<string, Uint8Array<ArrayBuffer>>;

/** The files of a tar archive that gzip packed. */
export async function unpacked(packed: Uint8Array<ArrayBuffer>): Promise<Files> {
  const bytes = new Uint8Array(await new Response(new Blob([packed]).stream().pipeThrough(new DecompressionStream("gzip"))).arrayBuffer());
  const files: Files = {}, text = (at: number, size: number) => new TextDecoder().decode(bytes.subarray(at, at + size)).replace(/\0.*/s, "");
  for (let at = 0; at + 512 <= bytes.length && bytes[at]; ) {
    const size = parseInt(text(at + 124, 12), 8), isFile = bytes[at + 156] === 0x30;
    if (isFile) files[text(at, 100).replace(/^\.\//, "")] = bytes.slice(at + 512, at + 512 + size);
    at += 512 + Math.ceil(size / 512) * 512;
  }
  return files;
}

/** Runs a program of theirs, and says what does not hold: what it has to write, in that order, or else how it ended. */
export interface Asked {
  program: string;
  given?: string[];
  variables?: Record<string, string>;
  directory?: string;
  says: string[];
  neverSays?: RegExp;
  status?: number;
}

export async function askedOf(machine: Machine, { program, given = [], variables = {}, directory = "/d", says, neverSays, status }: Asked): Promise<string | undefined> {
  let said = "";
  const hears = (bytes: Uint8Array) => void (said += new TextDecoder().decode(bytes));
  const running = await machine.run({ module: program, arguments: [program, ...given], variables, directory, output: hears, errors: hears }).catch((error: Error) => error);
  if (running instanceof Error) {
    said = running.message;
  } else {
    const end = await running.ended;
    if (end.failure) said += end.failure;
    if (status !== undefined && end.status !== status) return `${program} ${given.join(" ")}: it ended with ${end.status}`;
  }
  const lines = said.split("\n");
  let at = 0;
  for (const line of says) {
    const there = lines.findIndex((each, index) => index >= at && each.includes(line));
    if (there < 0) return `${program} ${given.join(" ")}: \`${line}' is not said there, ${lines.length} lines: ${said.slice(-600)}`;
    at = there + 1;
  }
  if (neverSays?.test(said)) return `${program} ${given.join(" ")}: ${said.match(neverSays)![0]}`;
  return undefined;
}

const plug = "/d/a/libplug.okso";

/** The questions, by what the answers show. */
export const questions: Record<string, Asked[]> = {
  "a program opens libraries, shares, holds and walks them, in many tasks": [{
    program: "/d/images.oke", given: ["/d"], status: 0, neverSays: /AFTER THE STORE|does not hold.*/,
    says: ["closing b", "letting b go", "plug b: ended", "closing b in a walk", "plug b: ended", "many tasks are done", "images: all hold",
      "plug a: ended, the store is there", "store: ended"],
  }],
  "libraries end with the program or with who held them, the last that began first": [
    { program: "/d/opens.oke", given: [plug, "plug_calls_own", "end"], says: ["ending", "plug a: ended, the store is there", "store: ended"], neverSays: /GOES ON/, status: 4 },
    { program: "/d/opens.oke", given: [plug, "plug_closes_itself", "left"], says: ["plug a: returned to", "answers 3", "plug a: ended, the store is there", "and is gone"] },
    { program: "/d/opens.oke", given: ["/d/libown.okso", "own_use", "task"], says: ["own: what it kept for the task ended", "answers 5", "own: ended", "and is gone"] },
  ],
  "a library is what its file holds: opened twice, often, in place of another and from bytes": [
    { program: "/d/opens.oke", given: [plug, "plug_policies"], says: ["answers 11"] },
    { program: "/d/opens.oke", given: [plug, "plug_calls_own", "twice"], says: ["the same image", "still answers 2"] },
    { program: "/d/opens.oke", given: [plug, "plug_calls_own", "often"], says: ["a thousand openings kept nothing"] },
    { program: "/d/opens.oke", given: ["d/called-first.okso", "first", "given"], directory: "/", says: ["answers 7"] },
    { program: "/d/opens.oke", given: ["d/called-first.okso", "first", "named", "d/called-second.okso", "second"], directory: "/",
      says: ["the first: ", "the second: ", "the first, replaced: ", "answers "] },
  ],
  "a library is found beside the program and along OKRUN_PATH, and is refused with the reason": [
    { program: "/first/images-next.oke", given: ["/d"], says: ["it needs STORE_1.1 of libstore-1.okso, and the one found provides up to STORE_1.0"] },
    { program: "/first/opens.oke", given: [plug, "plug_calls_own"], says: ["answers 2"] },
    { program: "/alone/opens.oke", given: ["libplug.okso", "plug_calls_own"], says: ["needs libstore-1.okso"] },
    { program: "/alone/opens.oke", given: ["libplug.okso", "plug_calls_own"], variables: { OKRUN_PATH: "/d" }, says: ["answers 2"] },
    { program: "/d/opens.oke", given: ["libplug.okso", "plug_calls_own"], says: ["libplug.okso is not beside the program"] },
    { program: "/d/opens.oke", given: ["/d/both/libfirst.okso", "first"], says: ["needs itself, through what it needs"] },
    { program: "/d/later.oke", says: ["oki_nothing_yet"], neverSays: /RAN/ },
  ],
};

/** What the program of code/ writes of the code that it wrote: as on a processor. */
export const coded = `sum 28\nhalf 100\nsum 5050\ncalls 35\none 7\nother 8\none 207\nother 208\ngoes on 67\nturns 5000050000\nparts 30
copy 16\nparent 17\nleft with 33\ndown 2005\nanswers 41\nanswers 141\nanswers 241\nanswers 42\nanswers 142\nanswers 242
answers 43\nanswers 143\nanswers 243\n`;

/** Where the questions have the files: all under /d, and programs alone with the first version of a library, or with none. */
export async function installed(machine: Machine, files: Files) {
  const put = (path: string, name: string) => machine.putFile(path, files[name], { executable: true });
  for (const name of Object.keys(files)) await put(name.startsWith("translated/") ? `/usr/lib/okbc/${name}` : name.startsWith("code/") ? `/${name}` : `/d/${name}`, name);
  await put("/first/libstore-1.okso", "old/libstore-1.okso");
  for (const name of ["images-next.oke", "opens.oke"]) await put(`/first/${name}`, name);
  await put("/alone/opens.oke", "opens.oke");
  await put("/alone/libplug.okso", "a/libplug.okso");
}
