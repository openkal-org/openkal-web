// The page: a machine whose files are those of the directory that is served, and one program in a terminal.
import { FitAddon } from "@xterm/addon-fit";
import { Terminal } from "@xterm/xterm";
import "@xterm/xterm/css/xterm.css";
import { Host } from "../../web/src/host.ts";
import { isolated } from "../../web/src/isolate.ts";
import { Machine, type MachineOptions } from "../../web/src/machine.ts";
import { fill, sizeOf, type Parts } from "./files.ts";

interface Settings extends Parts {
  volume: string;
  /** What is run, by its path and with its arguments; it is begun anew when it ends. Without it the host starts all. */
  start?: string[];
  /** HOME is where it begins. */
  variables: Record<string, string>;
  network?: string;
  /** Whoever has the page, who may start programs too; and whether that one keeps secrets (docs/spec/host.md). */
  host?: string;
  secrets?: boolean;
  translator?: string;
  /** How many bytes of the files are in memory at most, and what a program may grow to at least (`MachineOptions'). */
  held?: number;
  least?: number;
  greeting: string;
  /** What is typed as the page begins, a line each. */
  lines?: string[];
  /** Whoever serves the page is told what the screen shows. */
  shown?: boolean;
}

const screen = new Terminal({
  fontFamily: "ui-monospace, Menlo, monospace", fontSize: 14, cursorBlink: true, theme: { background: "#101014" },
});
const fit = new FitAddon();
screen.loadAddon(fit);
const place = document.getElementById("screen")!;
screen.open(place);
// A keyboard on the screen takes of what is seen, and not of the page.
const settle = () => {
  place.style.height = `${visualViewport!.height}px`;
  fit.fit();
};
settle();
place.addEventListener("pointerdown", ({ button }) => place.classList.toggle("asked", button === 2), true);
// Copying as in any page where something is selected; otherwise Ctrl+C is the program's. Pasting is the browser's own.
screen.attachCustomKeyEventHandler(({ type, code, ctrlKey, metaKey, shiftKey, altKey }) => {
  if (altKey || !(ctrlKey || metaKey) || (code !== "KeyC" && code !== "KeyV")) return true;
  if (code === "KeyV") return false;
  if (!screen.hasSelection()) return !shiftKey && !metaKey;
  if (type === "keydown") {
    void navigator.clipboard.writeText(screen.getSelection());
    screen.clearSelection();
  }
  return false;
});
const say = (text: string) => screen.write(text.replaceAll("\n", "\r\n"));
/** What came of it, for whoever serves the page. */
const report = (text: string) => void fetch("report", { method: "POST", body: text }).catch(() => {});

/** The machine and the room it has for files. Its volume is one page's at a time: this one waits for the other to be closed. */
async function begun(options: MachineOptions): Promise<[Machine, number]> {
  for (let isTold = false; ; isTold = true) {
    const machine = new Machine(options);
    try {
      return [machine, await machine.opened()];
    } catch (error) {
      machine.abandon();
      if (!String(error).includes("is open in another page")) throw error;
      if (!isTold) say("This page is open in another window or tab. It goes on here once that one is closed.\n");
    }
  }
}

async function run() {
  await isolated("isolating.js"); // where it is not, the machine says so
  const began = performance.now();
  const [kernel, settings] = await Promise.all([
    WebAssembly.compileStreaming(fetch("kernel.wasm")), fetch("settings.json").then((said) => said.json() as Promise<Settings>)]);
  const beside = (path?: string) => path && new URL(path, location.href.replace(/^http/, "ws")).href;
  const network = beside(settings.network), at = beside(settings.host);
  const host = at ? new Host(at) : undefined;
  const keeps = await Machine.keepsFiles();
  report(`begun: files are ${keeps ? "kept" : "in memory only"}; ${navigator.userAgent}; ${navigator.hardwareConcurrency} ` +
    `processors; storage ${JSON.stringify(await navigator.storage?.estimate())}`);
  const [machine, room] = await begun({
    kernel, volume: keeps ? settings.volume : undefined, files: keeps ? settings.held : undefined, least: settings.least,
    translator: settings.translator, network, lenient: true,
    secrets: settings.secrets ? host?.secrets : undefined,
    noted: (text) => {
      host?.note(text);
      if (settings.shown) report(text);
      say(`\x1b[2m${text.split("\n")[0]}\x1b[0m\n`);
    },
    translating: (name, percent) => {
      if (settings.shown) report(`${name}: ${percent} % translated`);
      // On one line, over itself.
      say(percent < 100 ? `\r\x1b[2m${name} is translated for this machine, once: ${percent} %\x1b[0m\x1b[K` : "\r\x1b[K");
    },
  });
  const size = sizeOf(settings);
  if (size > room)
    throw new Error(`This page has files of ${(size / 1e6).toFixed(0)} MB. This window keeps none, as a private one, and has ` +
      `memory for ${(room / 1e6).toFixed(0)} MB of them.\nOpen the page in an ordinary window.`);
  say("\x1b[?25l"); // no cursor until something can be typed
  let told = 0;
  await fill(machine, settings, (done, all, isLost) => {
    if (performance.now() - told < 250 && !isLost) return;
    told = performance.now();
    // Over what is there: a line that is cleared and written anew flickers.
    say(`\rfiles: ${(done / 1e6).toFixed(0)} of ${(all / 1e6).toFixed(0)} MB${isLost ? ", the connection is lost and asked for again" : " ".repeat(45)}`);
  });
  say("\r\x1b[K\x1b[?25h");
  for (const directory of ["/tmp", settings.variables.HOME]) await machine.putDirectory(directory);
  // A page that may be cleaned up would lose the volume; not every engine asks before it answers.
  void navigator.storage.persist?.();
  host?.serve(machine);

  const { start } = settings;
  if (!start) return;
  let unsaid = "";
  if (settings.shown)
    setInterval(() => {
      if (unsaid) report(unsaid);
      unsaid = "";
    }, 1000);
  const heard = new TextDecoder();
  const terminal = await machine.terminal(screen.cols, screen.rows, (bytes) => {
    if (settings.shown) unsaid += heard.decode(bytes, { stream: true });
    // A program that writes more than the screen shows waits for it.
    return new Promise((shown) => screen.write(bytes, shown));
  });
  screen.onData((keys) => terminal.type(keys));
  screen.focus();
  visualViewport!.addEventListener("resize", () => {
    settle();
    terminal.resize(screen.cols, screen.rows);
  });
  report(`ready in ${(performance.now() - began).toFixed(0)} ms`);
  say(settings.greeting);
  if (settings.volume && !keeps) say("\x1b[2mThis window keeps no files, as a private one: they are gone when it is closed.\x1b[0m\n");

  const [module] = start;
  for (let lines = settings.lines ?? []; ; lines = []) {
    const before = performance.now();
    const program = await machine.run({
      module, arguments: start, variables: { TERM: "xterm-256color", ...settings.variables },
      directory: settings.variables.HOME, terminal });
    for (const line of lines) terminal.type(`${line}\r`);
    const { status, terminated, failure } = await program.ended;
    report(`${module} ended: ${status}${terminated ? " (terminated)" : ""} ${failure ?? ""}`);
    say(`\r\n\x1b[2m[${failure?.split("\n")[0] ?? `${module} ended`}]\x1b[0m\r\n`);
    // One that cannot stay is not begun again and again.
    if (performance.now() - before < 1000) await new Promise((typed) => screen.onKey(typed));
  }
}

run().catch((error) => {
  report(`failed: ${error}\n${error?.stack ?? ""}`); // not every engine has the first in the second
  say(`\n${error?.message ?? error}\n`);
});
