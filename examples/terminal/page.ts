// Writes the page over a directory of files: what serve.ts serves, and an app carries.
//
//   node page.ts DIRECTORY OUT [--network] [--packed]
//
// DIRECTORY has `settings.json' (start, variables, greeting, translator, lines, held, least, shown) and `root/', the files of the machine. KERNEL
// and ESBUILD are files. With `--network' the page looks for a carrier and a host beside itself. With `--packed' the files
// are compressed, for a page that comes from another device: an app is compressed as a whole.
import { execFileSync } from "node:child_process";
import { createHash } from "node:crypto";
import { createReadStream } from "node:fs";
import { copyFile, lstat, mkdir, readdir, readFile, readlink, writeFile } from "node:fs/promises";
import { join } from "node:path";
import { parseArgs } from "node:util";
import { gzipSync } from "node:zlib";
import type { Listed, Parts } from "./files.ts";

export async function writePage(directory: string, out: string, { isServed = false, isPacked = false } = {}) {
  const here = import.meta.dirname;
  await mkdir(out, { recursive: true });
  execFileSync(process.env.ESBUILD!, [
    join(here, "main.ts"), ...["keeper", "task", "store", "isolating"].map((name) => join(here, `../../web/src/workers/${name}.ts`)),
    "--bundle", "--minify", "--log-level=warning", "--format=esm", "--target=es2024", "--entry-names=[name]", `--outdir=${out}`,
  ], { stdio: ["ignore", "ignore", "inherit"] });
  await copyFile(join(here, "index.html"), join(out, "index.html"));
  await copyFile(process.env.KERNEL!, join(out, "kernel.wasm"));

  // The files one behind the other, in the order of their names in the settings, cut into parts.
  const root = join(directory, "root");
  const files: Listed[] = [];
  const look = async (path: string) => {
    for (const name of (await readdir(join(root, path))).sort()) {
      const file = `${path}/${name}`, told = await lstat(join(root, file));
      if (told.isSymbolicLink()) files.push({ path: file, size: 0, link: await readlink(join(root, file)) });
      else if (told.isDirectory()) await look(file);
      else files.push({ path: file, size: told.size, executable: (told.mode & 0o100) !== 0 });
    }
  };
  await look("");
  const digestOf = (bytes: Uint8Array) => createHash("sha256").update(bytes).digest("hex");
  const kPart = 4 << 20, parts: string[] = [], part = Buffer.alloc(kPart);
  let filled = 0;
  await mkdir(join(out, "files"), { recursive: true });
  const write = async () => {
    const bytes = part.subarray(0, filled), name = digestOf(bytes);
    parts.push(name);
    await writeFile(join(out, "files", name), isPacked ? gzipSync(bytes) : bytes);
    filled = 0;
  };
  for (const file of files) {
    if (file.link !== undefined) continue;
    const digest = createHash("sha256");
    for await (let some of createReadStream(join(root, file.path)) as AsyncIterable<Buffer>) {
      digest.update(some);
      while (some.length) {
        const taken = some.copy(part, filled);
        some = some.subarray(taken);
        if ((filled += taken) === kPart) await write();
      }
    }
    file.digest = digest.digest("hex");
  }
  if (filled) await write();
  const listed: Parts = { files, parts, part: kPart, packed: isPacked };
  await writeFile(join(out, "settings.json"), JSON.stringify({
    volume: "terminal", ...JSON.parse(await readFile(join(directory, "settings.json"), "utf8")), ...listed,
    network: isServed ? "network" : undefined, host: isServed ? "host" : undefined,
  }));
}

if (import.meta.main) {
  const { values: { network, packed }, positionals: [directory, out] } =
    parseArgs({ allowPositionals: true, options: { network: { type: "boolean" }, packed: { type: "boolean" } } });
  await writePage(directory, out, { isServed: network, isPacked: packed });
}
