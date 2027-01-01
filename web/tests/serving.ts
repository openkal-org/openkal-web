// The server of openkal-web on this machine (apps/serve; SERVE is its file), and what a page reaches by it.
import { spawn } from "node:child_process";
import dgram from "node:dgram";
import { createServer } from "node:http";
import net, { type AddressInfo } from "node:net";
import { createInterface } from "node:readline";

export interface Serving {
  /** Of the page; and of the WebSocket by which it reaches the network. */
  address: string;
  network: string;
  /** What the page posts, or the program that is run by it says, a line each; and how it ended. */
  said(line: (text: string) => void): void;
  ended: Promise<number | null>;
  /** Enters a line for that program. */
  enter(line: string): void;
  /** Has it lose its sockets and listen again, as an app does that was suspended. */
  renew(): void;
  close(): void;
}

export async function serving(...given: string[]): Promise<Serving> {
  const program = spawn(process.env.SERVE!, given, { stdio: ["pipe", "pipe", "inherit"] });
  const lines = createInterface(program.stdout);
  const address = await new Promise<string>((begun, failed) => {
    lines.once("line", begun);
    program.once("error", failed);
    program.once("exit", (status) => failed(new Error(`${process.env.SERVE} ended with ${status}`)));
  });
  return {
    address,
    network: `${address.replace("http", "ws")}network`,
    said: (line) => void lines.on("line", line),
    // Once all of it was read.
    ended: new Promise((ended) => program.once("close", ended)),
    enter: (line) => void program.stdin.write(`${line}\n`),
    renew: () => void program.kill("SIGHUP"),
    close: () => void program.kill(),
  };
}

/** Where a page has the loopback of this machine. */
export const thisMachine = "192.0.2.1";
export const withNetwork = ["--network", "all", "--loopback-as", thisMachine];

/**
 * What the cases of the network speak to: it says everything back, by a connection and by datagrams; and a site, which lets
 * every page read all but `/closed.txt' and says which host and which field `x-of' it was asked with.
 */
export async function echoes() {
  const says = net.createServer({ allowHalfOpen: true }, (socket) => void socket.on("error", () => {}).pipe(socket));
  await new Promise<void>((listening) => says.listen(0, "127.0.0.1", listening));
  const letters = dgram.createSocket("udp4");
  letters.on("message", (bytes, from) => letters.send(bytes, from.port, from.address));
  await new Promise<void>((bound) => letters.bind(0, "127.0.0.1", bound));
  const site = createServer((request, answer) => {
    const open = request.url === "/closed.txt" ? {} : { "access-control-allow-origin": "*", "access-control-allow-headers": "x-of" };
    if (request.method === "OPTIONS") return void answer.writeHead(204, open).end();
    answer.writeHead(200, { "content-type": "text/plain", ...open }).end(`${request.url} for ${request.headers["x-of"]}\n`);
  });
  await new Promise<void>((listening) => site.listen(0, "127.0.0.1", listening));
  return {
    ports: { says: (says.address() as AddressInfo).port, letters: letters.address().port, site: (site.address() as AddressInfo).port },
    close() {
      site.close();
      says.close();
      letters.close();
    },
  };
}
