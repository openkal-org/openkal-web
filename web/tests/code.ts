// Makes what images.tgz has under code/: the program of okbc's tests/e2e/data/written as okbc translates it, and a module for each
// place of the code that it writes, which guest.c gives in okbc's place. It is run until nothing is lacking.
//
//   KERNEL=... GUEST=... node code.ts OKBC PROGRAM.oke DIRECTORY     OKBC: a command of this machine
import { spawnSync } from "node:child_process";
import { mkdir, readFile, writeFile } from "node:fs/promises";
import { join } from "node:path";
import { Machine } from "../src/machine.ts";
import { guestFile } from "./guest.ts";

const [, , okbc, program, directory] = process.argv;
await mkdir(directory, { recursive: true });
const made = async (...asked: string[]) => {
  const out = asked.at(-1)!, ran = spawnSync(okbc, [...asked.slice(0, -1), "--quiet", "-o", out], { encoding: "utf8" });
  if (ran.status) throw new Error(ran.stderr);
  return readFile(out);
};
const files: Record<string, Uint8Array> = { "program.wasm": await made(program, join(directory, "program.wasm")) };
const kernel = await WebAssembly.compile(await readFile(process.env.KERNEL!)), guest = await guestFile(await readFile(process.env.GUEST!));
for (;;) {
  const machine = new Machine({ kernel, translator: "/bin/okbc" });
  await machine.putFile("/bin/okbc", guest, { executable: true });
  await machine.putDirectory("/lacks");
  for (const [name, bytes] of Object.entries(files)) await machine.putFile(`/code/${name}`, bytes, { executable: true });
  let said = "";
  const hears = (bytes: Uint8Array) => void (said += new TextDecoder().decode(bytes));
  const { ended } = await machine.run({ module: "/code/program.wasm", arguments: ["program"], output: hears, errors: hears });
  const { failure = "" } = await ended, lacks = failure.match(/nothing was made before of \/code\/(none|(\d+)-(\d+))\.wasm/);
  if (!lacks) {
    console.log(said + failure);
    machine.abandon();
    process.exit(failure ? 1 : 0);
  }
  // Where the code lies is the part of the name that is not known here.
  const [, name, entry, sum] = lacks, file = join(directory, "code");
  const at = entry ? await place(machine, entry, sum) : 65536;
  await writeFile(file, entry ? await machine.readFile(`/lacks/${at}-${entry}-${sum}`) : new Uint8Array());
  files[`${name}.wasm`] = await made(file, "--written-at", String(at), ...(entry ? ["--entry", entry] : []), join(directory, `${name}.wasm`));
  machine.abandon();
}

/** The code begins behind the first 65536 bytes of a part of 262144 (src/written.ts), at or before its entry. */
async function place(machine: Machine, entry: string, sum: string): Promise<number> {
  for (let part = Math.floor(Number(entry) / 262144); part >= 0; --part) {
    const at = part * 262144 + 65536;
    if (at <= Number(entry) && (await machine.fileSize(`/lacks/${at}-${entry}-${sum}`)) !== undefined) return at;
  }
  throw new Error(`where the code of ${entry} lies is not known`);
}
