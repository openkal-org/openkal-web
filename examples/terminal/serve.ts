// Serves the page over a directory, whose files the machine of the page then has.
//
//   node serve.ts DIRECTORY [--port N] [--network all|others] [--word WORD] [--host ADDRESS --key FILE --cert FILE]
//
// The page is that of page.ts. KERNEL, ESBUILD and SERVE (apps/serve) are files. With a host, a key and a certificate the
// page is there for other devices, by https, which it needs for shared memory unless it is on this machine.
import { mkdtemp, readFile, rm } from "node:fs/promises";
import net from "node:net";
import { tmpdir } from "node:os";
import { join } from "node:path";
import tls from "node:tls";
import { parseArgs } from "node:util";
import { serving } from "../../web/tests/serving.ts";
import { writePage } from "./page.ts";

const { values: given, positionals: [directory] } = parseArgs({
  allowPositionals: true,
  options: {
    port: { type: "string", default: "8080" }, network: { type: "string" }, word: { type: "string" },
    host: { type: "string" }, key: { type: "string" }, cert: { type: "string" },
  },
});
const work = await mkdtemp(join(tmpdir(), "openkal-web-terminal-"));
await writePage(directory, work, { isServed: given.network !== undefined, isPacked: given.host !== undefined });

const origin = given.host && `https://${given.host}:${given.port}`;
const served = await serving(work, ...(given.network ? ["--network", given.network] : []),
  ...(given.word ? ["--word", given.word] : []), ...(origin ? ["--origin", origin] : ["--port", given.port]));
served.said((line) => console.log(new Date().toTimeString().slice(0, 8), line));
const { port, pathname } = new URL(served.address);
if (origin) {
  const secured = tls.createServer({ key: await readFile(given.key!), cert: await readFile(given.cert!) }, (socket) => {
    const inner = net.connect(Number(port), "127.0.0.1");
    socket.on("error", () => inner.destroy()).on("close", () => inner.destroy());
    inner.on("error", () => socket.destroy()).on("close", () => socket.destroy());
    socket.pipe(inner).pipe(socket);
  });
  // An address that is typed without its scheme is asked for by http: who comes so is led to the other.
  net.createServer((socket) => socket.on("error", () => socket.destroy()).once("data", (first) => {
    const kHandshake = 0x16;
    if (first[0] !== kHandshake) {
      const path = /^[A-Z]+ (\/[^\s]*) HTTP/.exec(first.toString("latin1"))?.[1] ?? "/";
      return void socket.end(`HTTP/1.1 307 Temporary Redirect\r\nLocation: ${origin}${path}\r\nContent-Length: 0\r\nConnection: close\r\n\r\n`);
    }
    socket.pause();
    socket.unshift(first);
    secured.emit("connection", socket);
  })).listen(Number(given.port), given.host);
}
console.log(origin ? `${origin}${pathname}` : served.address);

for (const signal of ["SIGINT", "SIGTERM"] as const)
  process.once(signal, async () => {
    served.close();
    await rm(work, { recursive: true, force: true });
    process.exit(0);
  });
