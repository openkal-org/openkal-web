// Runs the cases of page.ts in a browser: bundles them, serves them isolated, starts the browser named
// after `--' with the page's address, and says what came of it.
//
//   node tests/browser.ts -- <browser> <argument>...     ESBUILD, KERNEL, GUEST and SERVE are files
//
// With PROGRAM, the file of a translated program, that one is run in place of the cases, on a terminal;
// ARGUMENTS are its name and its arguments, as JSON. PAGES is how many pages share the cases, one after another, each in
// a browser started for it: an engine that has little for a page, and gets it back late, has less to hold at once.
import { execFileSync, spawn } from "node:child_process";
import { copyFile, mkdtemp, rm, writeFile } from "node:fs/promises";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { echoes, serving, withNetwork } from "./serving.ts";

const here = import.meta.dirname;
const [program, ...given] = process.argv.slice(process.argv.indexOf("--") + 1);
const work = await mkdtemp(join(tmpdir(), "openkal-web-"));
execFileSync(process.env.ESBUILD!, [
  join(here, "page.ts"), ...["keeper", "task", "store"].map((name) => join(here, `../src/workers/${name}.ts`)),
  "--bundle", "--log-level=warning", "--format=esm", "--target=es2024", "--entry-names=[name]", `--outdir=${work}`,
], { stdio: ["ignore", "ignore", "inherit"] });
await writeFile(join(work, "index.html"), '<!doctype html><script type="module" src="page.js"></script>');
await copyFile(process.env.KERNEL!, join(work, "kernel.wasm"));
await copyFile(process.env.GUEST!, join(work, "guest.wasm"));
if (process.env.PROGRAM) await copyFile(process.env.PROGRAM, join(work, "program.wasm"));

const served = await serving(work, ...withNetwork);
const echoing = await echoes();
await writeFile(join(work, "about.json"), JSON.stringify({
  outside: { network: served.network, ...echoing.ports, volumes: "", alone: true },
  program: process.env.PROGRAM && JSON.parse(process.env.ARGUMENTS ?? '["program"]'),
}));
interface Outcome { name: string; ms: number; failure?: string }
let heard: (outcome: Outcome | null) => void = () => {};
served.said((line) => heard(JSON.parse(line)));

let failed = 0;
function show({ name, ms, failure }: Outcome) {
  if (process.env.PROGRAM) return console.log(`${name}\n[${failure}, ${ms.toFixed(0)} ms]`);
  if (failure) ++failed;
  console.log(`${failure ? "failed" : "passed"}  ${name} (${ms.toFixed(0)} ms)${failure ? `: ${failure}` : ""}`);
}

async function inPage(address: string) {
  const all = Promise.withResolvers<void>();
  const met = new Set<string>();
  let last = "";
  heard = (outcome) => {
    if (!outcome) return all.resolve();
    // A browser loads a page again whose process ended.
    if (met.has(outcome.name)) return fail(`the page's process ended after "${last}"`);
    met.add(last = outcome.name);
    show(outcome);
  };
  // A group of its own, for it may be a script that starts another.
  const browser = spawn(program, [...given, address], { stdio: ["ignore", "ignore", "pipe"], detached: true });
  let complained = "";
  browser.stderr.setEncoding("utf8").on("data", (some: string) => {
    if (process.env.LOUD) process.stderr.write(some);
    complained = (complained + some).slice(-4000);
  });
  const fail = (what: string) => all.reject(new Error(`${what}; the last of what it wrote:\n${complained}`));
  browser.on("error", (error) => all.reject(error));
  browser.on("close", (status, signal) => fail(`the browser ended (${signal ?? status}) before the cases did`));
  const late = setTimeout(() => fail("the cases had not ended after two minutes"), 120_000);
  try {
    await all.promise;
  } finally {
    clearTimeout(late);
    try {
      process.kill(-browser.pid!);
    } catch {
      // It is no more.
    }
  }
}

const pages = Number(process.env.PAGES ?? 1);
try {
  for (let page = 1; page <= pages; ++page) await inPage(served.address + (pages > 1 ? `?${page}/${pages}` : ""));
} finally {
  served.close();
  echoing.close();
  await rm(work, { recursive: true, force: true });
}
process.exitCode = failed ? 1 : 0;
