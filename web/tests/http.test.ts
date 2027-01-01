// The HTTP end of the page's network, with a server of Node's behind `fetch' and clients before it: Node's over
// streams in memory, and curl, wget, Python's and git over a socket where this machine has them, through the TLS
// end as well where TLS=<tls.wasm> says one. node --test.
import { after, test } from "node:test";
import assert from "node:assert/strict";
import { execFile, spawn } from "node:child_process";
import { createHash } from "node:crypto";
import { mkdir, mkdtemp, readFile, rm, writeFile } from "node:fs/promises";
import { Agent, createServer, request, type IncomingMessage, type ServerResponse } from "node:http";
import { createServer as createSocketServer, type Socket } from "node:net";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { Duplex } from "node:stream";
import { gzipSync } from "node:zlib";
import { HttpEnd, type HttpOptions } from "../src/http.ts";
import { towards } from "../src/http-answers.ts";
import { Tls, type TlsEnd } from "../src/tls.ts";

const kMiB = 2 ** 20;
const sha = (bytes: Uint8Array | string) => createHash("sha256").update(bytes).digest("hex");

function numbers(seed: number) {
  let state = seed >>> 0 || 1;
  return (below: number) => {
    state ^= state << 13, state ^= state >>> 17, state ^= state << 5;
    return (state >>> 0) % below;
  };
}
const some = (seed: number, size: number) => {
  const next = numbers(seed), bytes = Buffer.alloc(size);
  for (let at = 0; at < size; ++at) bytes[at] = next(256);
  return bytes;
};
function cut(next: (below: number) => number, bytes: Uint8Array, each: (piece: Uint8Array) => void) {
  for (let at = 0; at < bytes.length; ) {
    const size = next(3) === 0 ? 1 + next(8) : 1 + next(3000);
    each(bytes.subarray(at, at + size));
    at += size;
  }
}

// --- The server behind `fetch'. ---

const work = await mkdtemp(join(tmpdir(), "openkal-http-"));
after(() => rm(work, { recursive: true, force: true }));
// The page's TLS end, where the machine built it. All that is awaited is awaited before the first case is named.
const tls = process.env.TLS ? new Tls(await WebAssembly.compile(await readFile(process.env.TLS))) : undefined;
const trusted = join(work, "authority.pem");
if (tls) await writeFile(trusted, tls.authority);
const file = some(3, 3 * kMiB);
const pattern = some(4, 64 * 1024);
/** What the server saw happen to requests it did not finish. */
const dropped: string[] = [];

async function read(incoming: IncomingMessage) {
  const parts: Buffer[] = [];
  for await (const part of incoming) parts.push(part);
  return Buffer.concat(parts);
}

async function serve(incoming: IncomingMessage, answer: ServerResponse) {
  const url = new URL(incoming.url!, "http://server");
  const head = incoming.method === "HEAD";
  if (url.pathname.startsWith("/repositories/")) return git(incoming, answer, url);
  switch (url.pathname) {
    case "/echo": {
      const body = await read(incoming);
      const told = JSON.stringify({ method: incoming.method, url: incoming.url, headers: incoming.headers, length: body.length, sha: sha(body) });
      answer.writeHead(200, { "content-type": "application/json", "content-length": Buffer.byteLength(told), "x-told": "yes" });
      return answer.end(told);
    }
    case "/file": {
      const range = /^bytes=(\d*)-(\d*)$/.exec(incoming.headers.range ?? "");
      if (!range) {
        answer.writeHead(200, { "content-type": "application/octet-stream", "content-length": file.length, "accept-ranges": "bytes" });
        return answer.end(head ? undefined : file);
      }
      const first = range[1] ? Number(range[1]) : file.length - Number(range[2]);
      const last = range[1] && range[2] ? Math.min(Number(range[2]), file.length - 1) : file.length - 1;
      if (first >= file.length) {
        answer.writeHead(416, { "content-range": `bytes */${file.length}`, "content-length": 0 });
        return answer.end();
      }
      answer.writeHead(206, { "content-type": "application/octet-stream", "content-length": last - first + 1,
        "content-range": `bytes ${first}-${last}/${file.length}` });
      return answer.end(file.subarray(first, last + 1));
    }
    case "/many": {
      let left = Number(url.searchParams.get("bytes"));
      answer.writeHead(200, { "content-type": "application/octet-stream" });
      while (left > 0) {
        const part = pattern.subarray(0, Math.min(left, pattern.length));
        left -= part.length;
        if (!answer.write(part)) await new Promise<void>((resolve) => {
          const go = () => (answer.off("drain", go).off("close", go), resolve());
          answer.on("drain", go).on("close", go);
        });
        if (answer.destroyed) return;
      }
      return answer.end();
    }
    case "/gzip": {
      const coded = gzipSync("hello ".repeat(1000));
      answer.writeHead(200, { "content-type": "text/plain", "content-encoding": "gzip", "content-length": coded.length });
      return answer.end(head ? undefined : coded);
    }
    case "/broken":
      answer.writeHead(200, { "content-type": "text/plain" });
      return answer.write("the first part", () => setTimeout(() => answer.destroy(), 20));
    case "/slow":
      await new Promise((resolve) => setTimeout(resolve, 60));
      return answer.end("slow");
    case "/never":
      incoming.socket.once("close", () => dropped.push("/never"));
      return;
    case "/redirect":
      answer.writeHead(302, { location: "/echo?moved" });
      return answer.end();
    case "/empty":
      answer.writeHead(200, { "content-length": 0 });
      return answer.end();
    case "/none":
      answer.writeHead(204);
      return answer.end();
    case "/same":
      answer.writeHead(304, { etag: '"a"' });
      return answer.end();
    default:
      answer.writeHead(404, "Nothing Here", { "content-type": "text/plain" });
      return answer.end(`nothing at ${url.pathname}\n`);
  }
}

// git's own server, as a web server runs it (CGI).
function git(incoming: IncomingMessage, answer: ServerResponse, url: URL) {
  const child = spawn("git", ["http-backend"], { env: {
    PATH: process.env.PATH, GIT_PROJECT_ROOT: work, GIT_HTTP_EXPORT_ALL: "1", PATH_INFO: url.pathname.slice("/repositories".length),
    QUERY_STRING: url.search.slice(1), REQUEST_METHOD: incoming.method, REMOTE_ADDR: "127.0.0.1",
    CONTENT_TYPE: incoming.headers["content-type"], CONTENT_LENGTH: incoming.headers["content-length"],
    HTTP_CONTENT_ENCODING: incoming.headers["content-encoding"], HTTP_GIT_PROTOCOL: incoming.headers["git-protocol"] as string,
  } });
  incoming.pipe(child.stdin);
  child.stdin.on("error", () => {});
  let head = Buffer.alloc(0);
  const readHead = (part: Buffer) => {
    head = Buffer.concat([head, part]);
    const at = head.indexOf("\r\n\r\n");
    if (at < 0) return;
    child.stdout.off("data", readHead);
    const fields: Record<string, string> = {};
    for (const line of `${head.subarray(0, at)}`.split("\r\n")) fields[line.slice(0, line.indexOf(":"))] = line.slice(line.indexOf(":") + 2);
    const status = parseInt(fields.Status ?? "200");
    delete fields.Status;
    answer.writeHead(status, fields);
    answer.write(head.subarray(at + 4));
    child.stdout.pipe(answer);
  };
  child.stdout.on("data", readHead);
}

const server = createServer((incoming, answer) => void serve(incoming, answer).catch(() => answer.destroy()));
await new Promise<void>((resolve) => server.listen(0, "127.0.0.1", resolve));
after(() => (server.closeAllConnections(), server.close()));
const there = `127.0.0.1:${(server.address() as { port: number }).port}`;
const plain: HttpOptions = { scheme: "http", host: () => there };

/** `fetch' as a page has it of another site: few fields of an answer can be read. */
const ofAnotherSite: typeof fetch = async (input, init) => {
  const response = await fetch(input, init);
  const readable = ["cache-control", "content-language", "content-length", "content-type", "expires", "last-modified", "pragma"];
  const shown = new Response(response.body, { status: response.status, statusText: response.statusText,
    headers: [...response.headers].filter(([name]) => readable.includes(name)) });
  Object.defineProperty(shown, "type", { value: "cors" });
  return shown;
};

// --- Before it: streams in memory. ---

interface Wire {
  end: HttpEnd;
  stream: Duplex;
  /** Whether the end said that it is over, and broken. */
  over: boolean[];
}

/** A connection in memory whose bytes are taken as they are wanted; `room' is told so. */
function wire(options: HttpOptions = plain, cuts?: (below: number) => number): Wire {
  const waiting: Uint8Array[] = [], over: boolean[] = [];
  let wanted = false, end: HttpEnd;
  const pump = () => {
    while (wanted && waiting.length) {
      const bytes = waiting.shift()!;
      end.room(bytes.length);
      wanted = stream.push(bytes);
    }
    if (wanted && over.length) wanted = false, stream.push(null);
  };
  const stream = Object.assign(new Duplex({
    read() {
      wanted = true;
      pump();
    },
    write(chunk: Buffer, _encoding, done) {
      if (cuts) cut(cuts, chunk, (piece) => end.take(piece));
      else end.take(chunk);
      done();
    },
    final(done) {
      end.finished();
      done();
    },
  }), { setKeepAlive() {}, setNoDelay() {}, setTimeout() {}, ref() {}, unref() {} });
  end = new HttpEnd(options, {
    out: (bytes) => {
      waiting.push(bytes);
      pump();
    },
    over: (isBroken) => {
      over.push(isBroken);
      pump();
    },
  });
  return { end, stream, over };
}

interface Answer {
  status: number;
  reason: string;
  fields: IncomingMessage["headers"];
  body: Buffer;
  whole: boolean;
}

/** What Node's client has for a request. */
function ask(path: string, { options = plain, method = "GET", headers = {} as Record<string, string>,
  body = undefined as Uint8Array | undefined, cuts = undefined as ((below: number) => number) | undefined } = {}) {
  const { stream } = wire(options, cuts);
  return new Promise<Answer>((resolve, reject) => {
    const sent = request({ host: there.split(":")[0], port: there.split(":")[1], path, method, headers, createConnection: () => stream }, (response) => {
      const parts: Buffer[] = [];
      const done = () => resolve({ status: response.statusCode!, reason: response.statusMessage!, fields: response.headers,
        body: Buffer.concat(parts), whole: response.complete });
      response.on("data", (part) => parts.push(part)).on("end", done).on("error", () => {}).on("close", done);
    }).on("error", reject);
    if (headers.expect) sent.on("continue", () => sent.end(body));
    else sent.end(body);
  });
}

/** Bytes given to an end as they are; all it gave until it was over or had nothing more to do. */
async function raw(text: string | Uint8Array, { options = plain, finishes = true } = {}) {
  const parts: Uint8Array[] = [], over: boolean[] = [];
  let quiet: NodeJS.Timeout, done!: () => void;
  const ended = new Promise<void>((resolve) => done = resolve);
  const end = new HttpEnd(options, {
    out: (bytes) => {
      parts.push(bytes);
      end.room(bytes.length);
    },
    over: (isBroken) => {
      over.push(isBroken);
      done();
    },
  });
  end.take(typeof text === "string" ? Buffer.from(text, "latin1") : text);
  if (finishes) end.finished();
  await Promise.race([ended, new Promise<void>((resolve) => quiet = setTimeout(resolve, 400))]);
  clearTimeout(quiet!);
  return { said: Buffer.concat(parts).toString("latin1"), over, end };
}
const statuses = (said: string) => [...said.matchAll(/HTTP\/1\.1 (\d{3}) /g)].map((found) => Number(found[1]));

test("an answer comes with its status, reason and fields, in chunks", async () => {
  const answer = await ask("/echo?a=1&b=%20", { headers: { "x-thing": "one" } });
  assert.equal(answer.status, 200);
  assert.equal(answer.fields["transfer-encoding"], "chunked");
  assert.equal(answer.fields["content-length"], undefined);
  assert.equal(answer.fields["x-told"], "yes");
  assert.equal(JSON.parse(`${answer.body}`).url, "/echo?a=1&b=%20");
  const missing = await ask("/nothing");
  assert.equal(missing.status, 404);
  assert.equal(missing.reason, "Nothing Here");
  assert.equal(`${missing.body}`, "nothing at /nothing\n");
  assert.equal((await ask("/redirect")).status, 200);
});

test("what of a request goes along", async () => {
  const seen: [string, RequestInit][] = [];
  const options: HttpOptions = { ...plain, fetch: (input, init) => (seen.push([`${input}`, init!]), fetch(input, init)) };
  const kept = { authorization: "Basic YTpi", range: "bytes=0-", "content-type": "application/x-git-upload-pack-request",
    accept: "application/x-git-upload-pack-result", "git-protocol": "version=2", "x-thing": "é", "if-match": '"a"' };
  const left = { "user-agent": "one/1", cookie: "a=b", "if-none-match": '"a"', "if-modified-since": "Thu, 01 Jan 2026 00:00:00 GMT",
    "proxy-authorization": "Basic YTpi", "upgrade-insecure-requests": "1", priority: "u=1", "accept-encoding": "compress",
    origin: "http://elsewhere", referer: "http://elsewhere/", "sec-fetch-site": "none", "x-hop": "1", connection: "keep-alive, x-hop" };
  const answer = await ask("/echo", { options, headers: { ...kept, ...left, pragma: "no-cache" } });
  const { headers } = JSON.parse(`${answer.body}`);
  for (const [name, value] of Object.entries(kept)) assert.equal(headers[name], value, name);
  const sent = new Headers(seen[0][1].headers);
  for (const name of Object.keys(left).concat("pragma", "cache-control", "host", "content-length"))
    assert.ok(!sent.has(name), name);
  const { mode, credentials, redirect, referrerPolicy, cache } = seen[0][1];
  assert.deepEqual([mode, credentials, redirect, referrerPolicy, cache], ["cors", "omit", "follow", "no-referrer", "no-store"]);
});

test("a request that writes keeps its conditions and what it says of caching", async () => {
  const fields = { "if-none-match": "*", "cache-control": "max-age=60", pragma: "no-cache" };
  const { headers } = JSON.parse(`${(await ask("/echo", { method: "PUT", headers: fields, body: Buffer.from("x") })).body}`);
  for (const [name, value] of Object.entries(fields)) assert.equal(headers[name], value, name);
});

test("which requests a site has to allow first", () => {
  const asks = (method: string, fields: [string, string][]) => towards({ method, fields, target: "/", isOld: false, stays: true, body: undefined }).asks;
  assert.deepEqual(asks("GET", [["accept", "*/*"], ["accept-language", "en-GB,en;q=0.5"], ["range", "bytes=10-"], ["user-agent", "a"]]), []);
  assert.deepEqual(asks("POST", [["content-type", "text/plain; charset=utf-8"]]), []);
  assert.deepEqual(asks("HEAD", [["authorization", "x"], ["git-protocol", "version=2"]]), ["authorization", "git-protocol"]);
  assert.deepEqual(asks("PUT", [["content-type", "application/json"]]), ["PUT", "content-type"]);
  assert.deepEqual(asks("GET", [["range", "bytes=-5"], ["accept", "a/b; q=\"1\""]]), ["range", "accept"]);
});

test("bodies by length, in chunks, and waited for, cut at random places", async () => {
  const next = numbers(5), body = some(6, 5 * kMiB);
  for (const headers of [{ "content-length": `${body.length}` }, { "transfer-encoding": "chunked" },
    { "content-length": `${body.length}`, expect: "100-continue" }] as Record<string, string>[]) {
    const told = JSON.parse(`${(await ask("/echo", { method: "PUT", headers, body, cuts: next })).body}`);
    assert.deepEqual([told.length, told.sha, told.headers["content-length"]], [body.length, sha(body), `${body.length}`]);
    assert.equal(told.headers.expect, undefined);
  }
  // Longer than the blocks that are held before they are made one.
  const long = some(7, 33 * kMiB + 5);
  const told = JSON.parse(`${(await ask("/echo", { method: "POST", body: long })).body}`);
  assert.deepEqual([told.length, told.sha], [long.length, sha(long)]);
  const chunks = "POST /echo HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n5;name=\"v\"\r\nhello\r\n0006 \r\n world\r\n0\r\nX-After: 1\r\n\r\n";
  assert.match((await raw(chunks)).said, new RegExp(sha("hello world")));
  assert.match((await raw("POST /echo HTTP/1.1\r\nContent-Length: 0\r\n\r\n")).said, /"length":0/);
  const waiting = await raw("POST /echo HTTP/1.1\r\nContent-Length: 2\r\nExpect: 100-continue\r\n\r\n", { finishes: false });
  assert.equal(waiting.said, "HTTP/1.1 100 Continue\r\n\r\n");
  waiting.end.close();
});

test("answers without a body", async () => {
  for (const [path, status, length] of [["/none", 204, undefined], ["/same", 304, undefined], ["/empty", 200, "0"]] as const) {
    const answer = await ask(path);
    assert.deepEqual([answer.status, answer.body.length, answer.whole], [status, 0, true], path);
    if (path === "/empty") assert.ok(answer.fields["content-length"] === length || answer.fields["transfer-encoding"] === "chunked");
    else assert.equal(answer.fields["transfer-encoding"], undefined, path);
  }
});

test("what the browser decoded is given as it is, and no length of it", async () => {
  const answer = await ask("/gzip", { headers: { "accept-encoding": "gzip" } });
  assert.equal(`${answer.body}`, "hello ".repeat(1000));
  assert.equal(answer.fields["content-encoding"], undefined);
  assert.equal(answer.fields["content-length"], undefined);
});

test("HEAD says a length only where it is that of the content", async () => {
  const length = async (path: string, fetched: typeof fetch = fetch) => {
    const answer = await ask(path, { method: "HEAD", options: { ...plain, fetch: fetched } });
    assert.deepEqual([answer.status, answer.body.length, answer.fields["transfer-encoding"]], [200, 0, undefined]);
    return answer.fields["content-length"];
  };
  assert.equal(await length("/file"), `${file.length}`);
  assert.equal(await length("/gzip"), undefined, "coded");
  assert.equal(await length("/file", ofAnotherSite), undefined, "the coding cannot be read");
});

test("parts of a file, and what the part is where the page cannot read it", async () => {
  const part = async (range: string, fetched: typeof fetch = fetch) =>
    ask("/file", { headers: { range }, options: { ...plain, fetch: fetched } });
  for (const [range, from, to, shown] of [
    ["bytes=100-199", 100, 200, "100-199"], [`bytes=${file.length - 10}-`, file.length - 10, file.length, `${file.length - 10}-${file.length - 1}`],
    ["bytes=7-999999999", 7, file.length, `7-${file.length - 1}`],
  ] as const) {
    const told = await part(range);
    assert.equal(told.status, 206);
    assert.equal(told.fields["content-range"], `bytes ${shown}/${file.length}`);
    const hidden = await part(range, ofAnotherSite);
    assert.equal(hidden.status, 206);
    assert.equal(hidden.fields["content-range"], `bytes ${shown}/*`);
    assert.ok(hidden.body.equals(file.subarray(from, to)));
  }
  assert.equal((await part("bytes=-10")).status, 206);
  const unknown = await part("bytes=-10", ofAnotherSite);
  assert.equal(unknown.status, 502);
  assert.match(`${unknown.body}`, /cannot read which/);
});

test("HTTP/1.0 ends a body by ending the connection, and stays where it can and is asked", async () => {
  const closed = await raw("GET /echo HTTP/1.0\r\n\r\nGET /echo HTTP/1.0\r\n\r\n", { finishes: false });
  assert.deepEqual(statuses(closed.said), [200]);
  assert.match(closed.said, /\r\nconnection: close\r\n/);
  assert.ok(!closed.said.includes("transfer-encoding"));
  assert.match(closed.said, new RegExp(`"host":"${there}"`), "the host of the connection is the one where none is named");
  assert.deepEqual(closed.over, [false]);
  // A body whose length is not known ends the connection though it asked to stay.
  const asked = "GET /none HTTP/1.0\r\nConnection: keep-alive\r\n\r\nGET /echo HTTP/1.0\r\nConnection: keep-alive\r\n\r\nGET /echo HTTP/1.0\r\n\r\n";
  const kept = await raw(asked, { finishes: false });
  assert.deepEqual(statuses(kept.said), [204, 200]);
  assert.match(kept.said, /^HTTP\/1\.1 204 [^]*?connection: keep-alive/);
  assert.deepEqual(kept.over, [false]);
});

test("requests behind one another are answered in their order, on one connection", async () => {
  const many = ["/slow", "/echo?2", "/none", "/echo?4"].map((path) => `GET ${path} HTTP/1.1\r\n\r\n`).join("");
  const told = await raw(many);
  assert.deepEqual(statuses(told.said), [200, 200, 204, 200]);
  assert.ok(told.said.indexOf("slow") < told.said.indexOf("echo?2"));
  assert.ok(told.said.indexOf("echo?2") < told.said.indexOf("echo?4"));
  // Node's client, with one connection that it keeps.
  const { stream, over } = wire();
  const agent = Object.assign(new Agent({ keepAlive: true, maxSockets: 1 }), { createConnection: () => stream });
  const get = (path: string) => new Promise<string>((resolve, reject) => {
    request({ agent, host: "127.0.0.1", port: there.split(":")[1], path }, (response) => {
      let body = "";
      response.on("data", (part) => body += part).on("end", () => resolve(body));
    }).on("error", reject).end();
  });
  assert.equal((await Promise.all([get("/slow"), get("/echo?b"), get("/slow")])).filter((body) => body === "slow").length, 2);
  assert.deepEqual(over, []);
  agent.destroy();
});

test("a whole address as the target, and a host of its own", async () => {
  const seen: string[] = [];
  const options: HttpOptions = { scheme: "https", host: () => "2001:db8::1", fetch: async (input) => (seen.push(`${input}`), new Response("x")) };
  for (const line of ["GET http://other.example:81/a?b HTTP/1.1\r\nHost: ignored", "GET /p HTTP/1.1\r\nHost: Named.Example:8443",
    "GET /p HTTP/1.1", "GET //two/slashes HTTP/1.1\r\nHost: h.example", "GET /p HTTP/1.1\r\nHost: [::1]:9"])
    await raw(`${line}\r\n\r\n`, { options });
  assert.deepEqual(seen, ["http://other.example:81/a?b", "https://named.example:8443/p", "https://[2001:db8::1]/p",
    "https://h.example//two/slashes", "https://[::1]:9/p"]);
  for (const line of ["OPTIONS * HTTP/1.1", "GET /p HTTP/1.1\r\nHost: a.example/b", "GET /p HTTP/1.1\r\nHost: u@a.example",
    "GET http://u:p@a.example/ HTTP/1.1", "GET ftp://a.example/ HTTP/1.1"])
    assert.deepEqual(statuses((await raw(`${line}\r\n\r\n`, { options })).said), [400], line);
  assert.equal(seen.length, 5);
  assert.deepEqual(statuses((await raw("GET /p HTTP/1.1\r\n\r\n", { options: { ...options, host: () => "" } })).said), [400]);
});

test("what cannot be read is refused, and the connection ends", async () => {
  const options = { ...plain, longestBody: 1000 };
  for (const [status, text] of [
    [400, "\x16\x03\x01\x02\x00"], [400, "SSH-2.0-OpenSSH_9.6\r\n"], [400, "GET /\r\n\r\n"], [400, "GET / HTTP/1.1\r\n folded\r\n\r\n"],
    [400, "GET / HTTP/1.1\r\nName : v\r\n\r\n"], [400, "GET / HTTP/1.1\r\nHost: a\r\nHost: b\r\n\r\n"], [400, "GET / HTTP/1.1\r\nA: b\rc\r\n\r\n"],
    [400, "POST / HTTP/1.1\r\nContent-Length: 1\r\nContent-Length: 2\r\n\r\n"], [400, "POST / HTTP/1.1\r\nContent-Length: -1\r\n\r\n"],
    [400, "POST / HTTP/1.1\r\nContent-Length: 3\r\nTransfer-Encoding: chunked\r\n\r\n"], [400, "POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n"],
    [400, "POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n1\r\nab\r\n"], [501, "POST / HTTP/1.1\r\nTransfer-Encoding: gzip, chunked\r\n\r\n"],
    [505, "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n"], [417, "POST / HTTP/1.1\r\nContent-Length: 1\r\nExpect: magic\r\n\r\n"],
    [413, "POST / HTTP/1.1\r\nContent-Length: 1001\r\nExpect: 100-continue\r\n\r\n"],
    [413, `POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n3e8\r\n${"x".repeat(1000)}\r\n1\r\n`],
    [431, `GET / HTTP/1.1\r\nLong: ${"x".repeat(70_000)}\r\n\r\n`], [431, `GET / HTTP/1.1\r\n${"A: b\r\n".repeat(20_000)}\r\n`],
    [431, "\r\n".repeat(40_000)], [501, "CONNECT a.example:443 HTTP/1.1\r\n\r\n"],
    [501, "GET /chat HTTP/1.1\r\nConnection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Version: 13\r\n\r\n"],
  ] as const) {
    const told = await raw(`${text}GET /echo HTTP/1.1\r\n\r\n`, { options });
    assert.deepEqual([statuses(told.said), told.over], [[status], [false]], JSON.stringify(text.slice(0, 60)));
    assert.match(told.said, /\r\nconnection: close\r\n/);
  }
  assert.match((await raw("GET /chat HTTP/1.1\r\nUpgrade: WebSocket\r\n\r\n")).said, /no WebSocket/);
  // Another upgrade than that is not taken up, as a server may (curl --http2, Java's client).
  assert.deepEqual(statuses((await raw("GET /echo HTTP/1.1\r\nConnection: Upgrade, HTTP2-Settings\r\nUpgrade: h2c\r\n\r\n")).said), [200]);
  // These are refused and the connection goes on.
  for (const line of ["TRACE /", "GET /echo", "HEAD /echo"]) {
    const told = await raw(`${line} HTTP/1.1\r\n${line === "TRACE /" ? "" : "Content-Length: 1\r\n"}\r\n${line === "TRACE /" ? "" : "x"}GET /echo HTTP/1.1\r\n\r\n`);
    assert.deepEqual(statuses(told.said), [501, 200], line);
  }
});

test("where nothing could be read it says what was asked for, and goes on", async () => {
  const options = { ...plain, advice: "Give the machine a carrier." };
  const told = await raw("PUT http://127.0.0.1:1/a HTTP/1.1\r\nAuthorization: x\r\n\r\nGET /echo HTTP/1.1\r\n\r\n", { options });
  assert.deepEqual(statuses(told.said), [502, 200]);
  assert.match(told.said, /This page could not read http:\/\/127\.0\.0\.1:1\/a\n/);
  assert.match(told.said, /ECONNREFUSED|bad port|fetch failed/);
  assert.match(told.said, /It was asked with PUT, authorization, which a site has to allow/);
  assert.match(told.said, /Give the machine a carrier\.\n/);
  const head = await raw("HEAD http://127.0.0.1:1/a HTTP/1.1\r\n\r\n", { options });
  assert.match(head.said, /^HTTP\/1\.1 502 [^]*\r\n\r\n$/);
});

test("an answer that breaks off breaks off for the program too", async () => {
  const answer = await ask("/broken");
  assert.deepEqual([answer.status, `${answer.body}`, answer.whole], [200, "the first part", false]);
  const told = await raw("GET /broken HTTP/1.1\r\n\r\n", { finishes: false });
  assert.ok(!told.said.endsWith("0\r\n\r\n"));
  assert.deepEqual(told.over, [true]);
});

test("a program that sends no more is answered, and then it is over", async () => {
  const whole = await raw("GET /slow HTTP/1.1\r\n\r\nGET /echo HTTP/1.1\r\n\r\n");
  assert.deepEqual([statuses(whole.said), whole.over], [[200, 200], [false]]);
  for (const part of ["", "GET /echo HTTP/1.1\r\n", "POST /echo HTTP/1.1\r\nContent-Length: 5\r\n\r\nab"]) {
    const told = await raw(part);
    assert.deepEqual([told.said, told.over], ["", [false]]);
  }
});

test("a program that is gone has its request aborted, and is given nothing", async () => {
  let given = 0;
  const end = new HttpEnd(plain, { out: () => ++given, over: () => assert.fail() });
  end.take(Buffer.from("GET /never HTTP/1.1\r\n\r\n"));
  await new Promise((resolve) => setTimeout(resolve, 100));
  end.close();
  end.take(Buffer.from("GET /echo HTTP/1.1\r\n\r\n"));
  end.finished();
  await new Promise((resolve) => setTimeout(resolve, 200));
  assert.equal(given, 0);
  assert.ok(dropped.includes("/never"));
});

test("200 MB to a program that reads slowly, in little memory", { timeout: 300_000 }, async () => {
  const size = 200 * kMiB;
  let ahead = 0, most = 0, held = 0, isDone = false, done!: () => void;
  const before = process.memoryUsage().arrayBuffers;
  const parts: Uint8Array[] = [];
  const end = new HttpEnd(plain, {
    out: (bytes) => {
      parts.push(bytes);
      most = Math.max(most, ahead += bytes.length);
    },
    over: () => {},
  });
  // The program takes a piece at a time, and now and then none for a while.
  const digest = createHash("sha256");
  let coded = Buffer.alloc(0), read = 0, isHead = true, turns = 0;
  const decode = (bytes: Uint8Array) => {
    coded = Buffer.concat([coded, bytes]);
    if (isHead) {
      const at = coded.indexOf("\r\n\r\n");
      if (at < 0) return;
      coded = coded.subarray(at + 4);
      isHead = false;
    }
    for (;;) {
      const at = coded.indexOf("\r\n");
      const length = at < 0 ? -1 : parseInt(`${coded.subarray(0, at)}`, 16);
      if (length < 0 || coded.length < at + length + 4) return;
      if (!length) return isDone = true, done();
      digest.update(coded.subarray(at + 2, at + 2 + length));
      read += length;
      coded = coded.subarray(at + length + 4);
    }
  };
  const take = () => {
    const bytes = parts.shift();
    if (bytes) {
      ahead -= bytes.length;
      end.room(bytes.length);
      decode(bytes);
    }
    held = Math.max(held, process.memoryUsage().arrayBuffers - before);
    if (!isDone) setTimeout(take, ++turns % 500 === 0 ? 30 : 0);
  };
  const ended = new Promise<void>((resolve) => done = resolve);
  end.take(Buffer.from(`GET /many?bytes=${size} HTTP/1.1\r\n\r\n`));
  take();
  await ended;
  assert.equal(read, size);
  const expected = createHash("sha256");
  for (let left = size; left > 0; left -= pattern.length) expected.update(pattern.subarray(0, Math.min(left, pattern.length)));
  assert.equal(digest.digest("hex"), expected.digest("hex"));
  assert.ok(most <= kMiB + 65536 + 16, `${most} bytes ahead`);
  assert.ok(held < 100 * kMiB, `${held} bytes of buffers`);
  end.close();
});

test("damaged requests end their own connection and no other", { timeout: 120_000 }, async () => {
  const sound = [
    "GET /a?b HTTP/1.1\r\nHost: a.example\r\nAccept: */*\r\n\r\n",
    "POST /a HTTP/1.1\r\nHost: a.example\r\nContent-Length: 11\r\n\r\nhello worldGET /b HTTP/1.1\r\n\r\n",
    "PUT /a HTTP/1.1\r\nTransfer-Encoding: chunked\r\nExpect: 100-continue\r\n\r\n5\r\nhello\r\n6;x=y\r\n world\r\n0\r\nT: 1\r\n\r\n",
    "HEAD http://a.example/c HTTP/1.0\r\nConnection: keep-alive\r\nRange: bytes=0-1\r\n\r\nGET / HTTP/1.0\r\n\r\n",
  ].map((text) => Buffer.from(text));
  const options: HttpOptions = { ...plain, longestBody: 5000, fetch: async () => new Response("x") };
  const next = numbers(8), seen = new Set<number>();
  for (let round = 0; round < 6000; ++round) {
    let bytes = Buffer.from(sound[next(sound.length)]);
    for (let times = next(5); times; --times) {
      const at = next(bytes.length + 1);
      switch (next(6)) {
        case 0: if (bytes.length) bytes[next(bytes.length)] = next(256); break;
        case 1: bytes = Buffer.concat([bytes.subarray(0, at), bytes.subarray(at + next(20))]); break;
        case 2: bytes = Buffer.concat([bytes.subarray(0, at), bytes.subarray(at, at + next(40)), bytes.subarray(at)]); break;
        case 3: bytes = Buffer.concat([bytes.subarray(0, at), Buffer.from(["\r\n", "\n", ":", " ", "0", "ffffffffff", "\0"][next(7)]), bytes.subarray(at)]); break;
        case 4: bytes = bytes.subarray(0, at); break;
        case 5: bytes = Buffer.concat([bytes, some(round, next(200))]); break;
      }
    }
    const parts: Uint8Array[] = [];
    let overs = 0, done!: () => void;
    const over = new Promise<void>((resolve) => done = resolve);
    const end = new HttpEnd(options, { out: (part) => (parts.push(part), end.room(part.length)), over: () => (++overs, done()) });
    cut(next, bytes, (piece) => end.take(piece));
    end.finished();
    await over;
    assert.equal(overs, 1);
    const said = Buffer.concat(parts).toString("latin1");
    assert.ok(!said || said.startsWith("HTTP/1.1 "), said);
    for (const status of statuses(said)) seen.add(status);
  }
  for (const status of [100, 200, 400]) assert.ok(seen.has(status), `${status} among ${[...seen]}`);
  assert.equal((await ask("/echo")).status, 200);
});

// --- Programs of this machine, over sockets: plain, and through the TLS end. ---

/**
 * A port at which each connection is one of the page's network. What a program asks of the port's own address is read
 * from the server (`instead').
 */
async function bridge(isSecure: boolean, more: Partial<HttpOptions> = {}) {
  const sockets = new Set<Socket>();
  let address = "";
  const listener = createSocketServer({ allowHalfOpen: true }, (socket) => {
    sockets.add(socket);
    let secure: TlsEnd | undefined;
    const send = (bytes: Uint8Array) => void socket.write(bytes, () => http.room(bytes.length));
    const http: HttpEnd = new HttpEnd(
      { scheme: isSecure ? "https" : "http", host: () => secure?.host ?? "127.0.0.1",
        instead: (url) => url.startsWith(`${address}/`) ? `http://${there}${url.slice(address.length)}` : undefined, ...more },
      { out: (bytes) => secure ? secure.write(bytes) : send(bytes),
        over: (isBroken) => {
          if (!isBroken) secure?.finish();
          if (isBroken && !secure) socket.resetAndDestroy();
          else socket.end();
        } });
    if (isSecure) secure = tls!.open("127.0.0.1",
      { out: send, came: (bytes) => http.take(bytes), finished: () => http.finished(), failed: () => socket.destroy() });
    socket.on("data", (bytes) => secure ? secure.take(bytes) : http.take(bytes))
      .on("end", () => http.finished())
      .on("close", () => (http.close(), secure?.close(), sockets.delete(socket)))
      .on("error", () => {});
  });
  await new Promise<void>((resolve) => listener.listen(0, "127.0.0.1", resolve));
  after(() => (sockets.forEach((socket) => socket.destroy()), listener.close()));
  address = `${isSecure ? "https" : "http"}://127.0.0.1:${(listener.address() as { port: number }).port}`;
  return address;
}

const environment: NodeJS.ProcessEnv = Object.fromEntries(Object.entries(process.env).filter(([name]) => !/_proxy$/i.test(name)));

/** Runs a program of this machine: what it said and how it ended, or nothing where it is not there. */
const run = (program: string, args: string[], { cwd = work, env = {} as NodeJS.ProcessEnv, input = "" } = {}) =>
  new Promise<{ code: number; out: Buffer; said: string } | undefined>((resolve) => {
    const child = execFile(program, args, { cwd, env: { ...environment, ...env }, timeout: 120_000, maxBuffer: 64 * kMiB, encoding: "buffer" },
      (error, stdout, stderr) => {
        if (error?.code === "ENOENT") return resolve(undefined);
        resolve({ code: error ? Number(error.code ?? 1) : 0, out: stdout, said: `${stderr}` });
      });
    child.stdin?.on("error", () => {});
    child.stdin?.end(input);
  });

const schemes = [false, ...tls ? [true] : []];
const named = (isSecure: boolean) => isSecure ? "https" : "http";

for (const isSecure of schemes) {
  test(`curl, ${named(isSecure)}`, async (context) => {
    const at = await bridge(isSecure), hidden = await bridge(isSecure, { fetch: ofAnotherSite });
    const curl = (...args: string[]) => run("curl", ["-sS", "--fail-with-body", "--noproxy", "*", ...isSecure ? ["--cacert", trusted] : [], ...args]);
    const got = await curl(`${at}/file`);
    if (!got) return context.skip("no curl");
    assert.ok(got.out.equals(file), got.said);
    await writeFile(join(work, "upload"), file);
    const told = async (...args: string[]) => JSON.parse(`${(await curl(...args, `${at}/echo`))!.out}`);
    for (const args of [["--data-binary", "@upload"], ["-H", "Transfer-Encoding: chunked", "--data-binary", "@upload"], ["-T", "upload"]])
      assert.deepEqual([(await told(...args)).length, (await told(...args)).sha], [file.length, sha(file)], args.join(" "));
    assert.equal((await told("--http1.0")).method, "GET");
    const head = await curl("-I", `${at}/file`);
    assert.match(`${head!.out}`, new RegExp(`content-length: ${file.length}`), head!.said);
    // Going on where a download stopped, also where the page cannot read which part came.
    for (const from of [at, hidden]) {
      await writeFile(join(work, "partly"), file.subarray(0, 100_000));
      const resumed = await curl("-C", "-", "-o", "partly", `${from}/file`);
      assert.equal(resumed!.code, 0, resumed!.said);
      assert.ok((await readFile(join(work, "partly"))).equals(file));
    }
    // One connection for several.
    const two = await curl("-v", `${at}/echo`, `${at}/echo`);
    assert.match(two!.said, /Re-using existing connection|Reusing existing/);
    const broken = await curl(`${at}/broken`);
    assert.notEqual(broken!.code, 0, "an answer that broke off is not taken for whole");
    const nowhere = await bridge(isSecure, { instead: () => "http://127.0.0.1:1/", advice: "Try a carrier." });
    const failed = await curl(`${nowhere}/a`);
    assert.equal(failed!.code, 22, failed!.said);
    assert.match(`${failed!.out}`, /This page could not read [^]*Try a carrier\./);
  });

  test(`wget, ${named(isSecure)}`, async (context) => {
    const at = await bridge(isSecure), hidden = await bridge(isSecure, { fetch: ofAnotherSite });
    const wget = (...args: string[]) => run("wget", ["--no-proxy", "--no-hsts", "-nv", ...isSecure ? [`--ca-certificate=${trusted}`] : [], ...args]);
    const got = await wget("-O", "-", `${at}/file`);
    if (!got) return context.skip("no wget");
    assert.ok(got.out.equals(file), got.said);
    for (const from of [at, hidden]) {
      await writeFile(join(work, "file"), file.subarray(0, 100_000));
      const resumed = await wget("-c", `${from}/file`);
      assert.equal(resumed!.code, 0, resumed!.said);
      assert.ok((await readFile(join(work, "file"))).equals(file));
    }
  });

  test(`Python's urllib, ${named(isSecure)}`, async (context) => {
    const at = await bridge(isSecure);
    const script = `
import hashlib, json, ssl, sys, urllib.request
handlers = [urllib.request.ProxyHandler({})]
if sys.argv[1].startswith("https"):
    if not ssl.HAS_TLSv1_3:
        raise SystemExit(77)
    handlers.append(urllib.request.HTTPSHandler(context=ssl.create_default_context(cafile=sys.argv[2])))
opener = urllib.request.build_opener(*handlers)
print(hashlib.sha256(opener.open(sys.argv[1] + "/file").read()).hexdigest())
told = json.load(opener.open(urllib.request.Request(sys.argv[1] + "/echo", data=b"x" * 100000)))
print(told["length"])
try:
    opener.open(sys.argv[1] + "/nothing")
except urllib.error.HTTPError as error:
    print(error.code, error.reason, error.read().decode(), end="")
`;
    const told = await run("python3", ["-I", "-c", script, at, trusted]);
    if (!told || told.code === 77) return context.skip("no python3");
    assert.equal(`${told.out}`, `${sha(file)}\n100000\n404 Nothing Here nothing at /nothing\n`, told.said);
  });

  test(`git clones, fetches and pushes, ${named(isSecure)}`, { timeout: 300_000 }, async (context) => {
    const at = await bridge(isSecure);
    const directory = join(work, `git-${named(isSecure)}`);
    await mkdir(directory);
    // The authority is named in the configuration: some builds of git add to what `GIT_SSL_CAINFO' says.
    await writeFile(join(directory, "config"), "[user]\n name = A\n email = a@example.invalid\n[init]\n defaultBranch = main\n" +
      (isSecure ? `[http]\n sslCAInfo = ${trusted}\n` : ""));
    const env = { HOME: directory, GIT_CONFIG_NOSYSTEM: "1", GIT_CONFIG_GLOBAL: join(directory, "config"), GIT_TERMINAL_PROMPT: "0" };
    const repository = `${named(isSecure)}.git`;
    const found = await run("git", ["--exec-path"]);
    if (!found) return context.skip("no git");
    // Git's own binary: a `git' that is a wrapper may set the certificates itself, over the configuration.
    const program = join(`${found.out}`.trim(), "git");
    const gitIn = async (cwd: string, ...args: string[]) => {
      const told = await run(program, args, { cwd, env });
      assert.equal(told?.code, 0, `git ${args.join(" ")}: ${told?.said}`);
      return `${told!.out}`.trim();
    };
    const origin = join(work, repository), first = join(directory, "first"), second = join(directory, "second");
    await gitIn(work, "init", "--bare", "-q", repository);
    await gitIn(origin, "config", "http.receivepack", "true");
    const url = `${at}/repositories/${repository}`;
    await gitIn(directory, "clone", "-q", url, "first");
    await writeFile(join(first, "large"), some(9, 3 * kMiB));  // more than git holds to send at once: chunks
    await gitIn(first, "add", "large");
    await gitIn(first, "commit", "-qm", "one");
    await gitIn(first, "push", "-q", "origin", "main");
    await gitIn(directory, "clone", "-q", url, "second");
    assert.ok((await readFile(join(second, "large"))).equals(some(9, 3 * kMiB)));
    for (let commit = 0; commit < 30; ++commit) {
      await writeFile(join(first, `file-${commit}`), `${commit}\n`);
      await gitIn(first, "add", ".");
      await gitIn(first, "commit", "-qm", `more ${commit}`);
    }
    await gitIn(first, "push", "-q", "origin", "main");
    await gitIn(second, "pull", "-q");
    assert.equal(await gitIn(second, "rev-parse", "HEAD"), await gitIn(first, "rev-parse", "HEAD"));
  });
}
