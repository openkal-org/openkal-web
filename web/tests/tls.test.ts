// The TLS end of the page's network against clients that are not it: Node's own over streams in memory, and
// OpenSSL's, curl's and Python's over a socket where this machine has them. TLS=<tls.wasm> node --test.
import { after, test } from "node:test";
import assert from "node:assert/strict";
import { execFile } from "node:child_process";
import { createHash, X509Certificate } from "node:crypto";
import { mkdtemp, readFile, rm, writeFile } from "node:fs/promises";
import { request } from "node:https";
import { createServer } from "node:net";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { Duplex } from "node:stream";
import { connect, type ConnectionOptions, type TLSSocket } from "node:tls";
import { Tls, type TlsEnd, type TlsEvents } from "../src/tls.ts";

const module = await WebAssembly.compile(await readFile(process.env.TLS!));
const tls = new Tls(module);
const kDay = 86_400_000;

/** Numbers that are the same in every run. */
function numbers(seed: number) {
  let state = seed >>> 0 || 1;
  return (below: number) => {
    state ^= state << 13, state ^= state >>> 17, state ^= state << 5;
    return (state >>> 0) % below;
  };
}
const some = (next: (below: number) => number, size: number) => {
  const bytes = Buffer.alloc(size);
  for (let at = 0; at < size; ++at) bytes[at] = next(256);
  return bytes;
};
/** In pieces of random sizes, most of them small. */
function cut(next: (below: number) => number, bytes: Uint8Array, each: (piece: Uint8Array) => void) {
  for (let at = 0; at < bytes.length; ) {
    const size = next(4) === 0 ? 1 + next(16) : 1 + next(40_000);
    each(bytes.subarray(at, at + size));
    at += size;
  }
}

interface Server {
  end: TlsEnd;
  came: Buffer[];
  finished: Promise<void>;
  failed: Promise<string>;
  why: string | undefined;
}
interface Wanted {
  address?: string;
  from?: Tls;
  /** What the server does as bytes arrive. */
  came?(bytes: Uint8Array, server: Server): void;
  /** Cuts what goes either way at random places. */
  cuts?: (below: number) => number;
}

/** A client of Node's and an end of the module's, with nothing between them. */
function pair(options: ConnectionOptions, wanted: Wanted = {}): { client: TLSSocket; server: Server } {
  const { from = tls, cuts } = wanted;
  const pieces = (bytes: Uint8Array, each: (piece: Uint8Array) => void) => cuts ? cut(cuts, bytes, each) : each(bytes);
  let finished!: () => void, failed!: (why: string) => void;
  const server: Server = {
    end: undefined!, came: [], why: undefined,
    finished: new Promise<void>((resolve) => finished = resolve),
    failed: new Promise<string>((resolve) => failed = resolve),
  };
  const wire = new Duplex({
    read() {},
    write(chunk: Buffer, _encoding, done) {
      pieces(chunk, (piece) => server.end.take(piece));
      done();
    },
  });
  server.end = from.open(wanted.address ?? "192.0.2.1", {
    out: (bytes) => pieces(bytes, (piece) => wire.push(piece)),
    came: (bytes) => {
      server.came.push(Buffer.from(bytes));
      wanted.came?.(bytes, server);
    },
    finished: () => finished(),
    failed: (why) => failed(server.why = why),
  });
  return { client: connect({ ca: from.authority, ...options, socket: wire }), server };
}

const secured = (client: TLSSocket) => new Promise<void>((resolve, reject) => {
  client.once("secureConnect", resolve).once("error", reject);
});
const all = (client: TLSSocket) => new Promise<Buffer>((resolve, reject) => {
  const parts: Buffer[] = [];
  client.on("data", (part) => parts.push(part)).once("end", () => resolve(Buffer.concat(parts))).once("error", reject);
});
/** The server answers what it hears first, and finishes. */
const answering = (answer: string): Wanted => ({
  came: (_bytes, { end }) => {
    end.write(Buffer.from(answer));
    end.finish();
  },
});

async function speaks(options: ConnectionOptions, wanted: Wanted = {}) {
  const { client, server } = pair(options, { ...answering("pong"), ...wanted });
  await secured(client);
  const answer = all(client);
  client.write("ping");
  assert.equal(`${await answer}`, "pong");
  assert.equal(Buffer.concat(server.came).toString(), "ping");
  const certificate = client.getPeerX509Certificate()!;
  const told = { client, server, certificate, protocol: client.getProtocol(), cipher: client.getCipher().standardName };
  client.end();
  await server.finished;
  server.end.close();
  return told;
}

test("the authority is one, says what it is, and is a certificate authority", () => {
  const authority = new X509Certificate(tls.authority);
  assert.equal(authority.subject, "CN=This page's network (openkal-web)");
  assert.equal(authority.issuer, authority.subject);
  assert.ok(authority.ca);
  assert.ok(authority.verify(authority.publicKey));
  assert.ok(Date.parse(authority.validFrom) < Date.now() - kDay / 2);
  assert.notEqual(new Tls(module).authority, tls.authority, "each has its own");
});
test("TLS 1.3 and 1.2, each suite and group", async () => {
  for (const version of ["TLSv1.3", "TLSv1.2"] as const) {
    const one = { servername: "versions.example", minVersion: version, maxVersion: version };
    const suites = version === "TLSv1.3"
      ? ["TLS_CHACHA20_POLY1305_SHA256", "TLS_AES_128_GCM_SHA256", "TLS_AES_256_GCM_SHA384"]
      : ["ECDHE-ECDSA-CHACHA20-POLY1305", "ECDHE-ECDSA-AES128-GCM-SHA256", "ECDHE-ECDSA-AES256-GCM-SHA384"];
    // The last makes a TLS 1.3 client begin again. In TLS 1.2 a client names P-256 for the certificate's sake too.
    const curves = version === "TLSv1.3" ? ["X25519", "P-256", "P-384:P-256"] : ["X25519:P-256", "P-256", "P-384:P-256"];
    for (const ciphers of suites)
      for (const ecdhCurve of curves) {
        const told = await speaks({ ...one, ciphers, ecdhCurve });
        assert.equal(told.protocol, version);
        assert.equal(told.server.end.host, "versions.example");
      }
  }
  // Nothing older, and no suite without an ephemeral key or an authenticated cipher.
  for (const options of [
    { maxVersion: "TLSv1.1", minVersion: "TLSv1", ciphers: "DEFAULT@SECLEVEL=0" },
    { maxVersion: "TLSv1.2", ciphers: "ECDHE-ECDSA-AES128-SHA256" },
  ] as ConnectionOptions[]) {
    const { client, server } = pair({ servername: "old.example", ...options });
    await assert.rejects(secured(client));
    server.end.close();
  }
});

test("the certificate is for the name the client says, and as strict readers want it", async () => {
  const { certificate } = await speaks({ servername: "Name.Example" });
  assert.equal(certificate.subjectAltName, "DNS:name.example");
  assert.equal(certificate.subject, "CN=name.example");
  assert.ok(!certificate.ca);
  assert.deepEqual(certificate.keyUsage, ["1.3.6.1.5.5.7.3.1"], "serverAuth");
  assert.ok(certificate.verify(new X509Certificate(tls.authority).publicKey));
  assert.ok(certificate.checkIssued(new X509Certificate(tls.authority)));
  assert.ok(Date.parse(certificate.validTo) - Date.parse(certificate.validFrom) <= 397 * kDay);
  assert.ok(Date.parse(certificate.validTo) > Date.now() + 300 * kDay);
  // A name longer than a common name may be.
  const long = `${"a".repeat(60)}.${"b".repeat(60)}.${"c".repeat(60)}.example`;
  assert.equal((await speaks({ servername: long })).certificate.subjectAltName, `DNS:${long}`);
});

test("a client that says no name is shown one for the address it connected to", async () => {
  for (const [address, named] of [
    ["192.0.2.7", "IP Address:192.0.2.7"],
    ["2001:db8::7", "IP Address:2001:DB8:0:0:0:0:0:7"],
    ["[2001:db8::8]", "IP Address:2001:DB8:0:0:0:0:0:8"],
    ["plain.example.", "DNS:plain.example"],
  ]) {
    const host = address.replace(/^\[|\]$|\.$/g, "");
    const { certificate, server } = await speaks({ host }, { address });
    assert.equal(certificate.subjectAltName, named);
    assert.equal(server.end.host, undefined);
  }
  for (const address of ["", "not a name", "x".repeat(300), "a..b", "nul\0.example"]) {
    const { client, server } = pair({ host: "localhost" }, { address });
    await assert.rejects(secured(client), /unrecognized name/, JSON.stringify(address));
    assert.match(await server.failed, /no certificate/);
    server.end.close();
  }
});

test("each name has one certificate, made once", async () => {
  const of = async (servername: string) => (await speaks({ servername })).certificate.fingerprint256;
  const one = await of("one.example"), two = await of("two.example");
  assert.notEqual(one, two);
  assert.equal(await of("ONE.example"), one);
  assert.equal(await of("two.example"), two);
});

test("more names than are kept, and those that connections have stay", async () => {
  const held = pair({ servername: "held.example" });
  await secured(held.client);
  const before = held.client.getPeerX509Certificate()!.fingerprint256;
  const first = (await speaks({ servername: "first.many.example" })).certificate.fingerprint256;
  for (let name = 0; name < 1100; ++name) {
    const { client, server } = pair({ servername: `n${name}.many.example` });
    await secured(client);
    server.end.close();
    client.destroy();
  }
  assert.equal((await speaks({ servername: "held.example" })).certificate.fingerprint256, before);
  assert.notEqual((await speaks({ servername: "first.many.example" })).certificate.fingerprint256, first);
  held.server.end.close();
  held.client.destroy();
});

test("http/1.1 is offered, and alone", async () => {
  for (const ALPNProtocols of [["h2", "http/1.1"], ["http/1.1"]])
    assert.equal((await speaks({ servername: "alpn.example", ALPNProtocols })).client.alpnProtocol, "http/1.1");
  assert.equal((await speaks({ servername: "alpn.example" })).client.alpnProtocol, false);
  const { client, server } = pair({ servername: "alpn.example", ALPNProtocols: ["h2"] });
  await assert.rejects(secured(client), /no application protocol/);
  assert.match(await server.failed, /http\/1\.1 not among them/);
});

test("Node's https client has its answer", async () => {
  const answer = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\nConnection: close\r\n\r\nhello";
  const { client, server } = pair({ servername: "web.example" }, answering(answer));
  const got = await new Promise<string>((resolve, reject) => {
    request({ host: "web.example", path: "/a", createConnection: () => client }, (response) => {
      let body = "";
      response.on("data", (part) => body += part).on("end", () => resolve(`${response.statusCode} ${body}`));
    }).on("error", reject).end();
  });
  assert.equal(got, "200 hello");
  assert.match(Buffer.concat(server.came).toString(), /^GET \/a HTTP\/1\.1\r\n/);
  server.end.close();
});

test("10 MB each way, cut at random places", { timeout: 60_000 }, async () => {
  const next = numbers(2), size = 10 * 2 ** 20;
  const up = some(next, size), down = some(next, size);
  const sha = (bytes: Uint8Array) => createHash("sha256").update(bytes).digest("hex");
  for (const maxVersion of ["TLSv1.3", "TLSv1.2"] as const) {
    let heard = 0;
    const { client, server } = pair({ servername: "large.example", maxVersion }, {
      cuts: next,
      came: (bytes, { end }) => {
        if ((heard += bytes.length) < size) return;
        cut(next, down, (piece) => end.write(piece));
        end.finish();
      },
    });
    const answer = all(client);
    cut(next, up, (piece) => client.write(piece));
    assert.equal(sha(await answer), sha(down));
    assert.equal(sha(Buffer.concat(server.came)), sha(up));
    server.end.close();
  }
  // Neither way was all of it in the module at once.
  assert.ok(tls.size < 8 * 2 ** 20, `${tls.size} bytes`);
});

test("many connections at once", async () => {
  await Promise.all(Array.from({ length: 64 }, async (_, number) => {
    const servername = `at-once-${number % 8}.example`, said = `${number}`.repeat(1000);
    const { client, server } = pair({ servername, maxVersion: number % 2 ? "TLSv1.2" : "TLSv1.3" }, {
      cuts: numbers(number + 1),
      came: (bytes, { end }) => end.write(bytes),
    });
    await secured(client);
    const parts: Buffer[] = [];
    await new Promise<void>((resolve, reject) => {
      client.on("error", reject).on("data", (part) => {
        parts.push(part);
        if (Buffer.concat(parts).length >= said.length) resolve();
      });
      client.write(said);
    });
    assert.equal(Buffer.concat(parts).toString(), said);
    assert.equal(server.end.host, servername);
    server.end.close();
    client.destroy();
  }));
});

test("either side ends what it says, and still hears", async () => {
  for (const maxVersion of ["TLSv1.3", "TLSv1.2"] as const) {
    // The program ends first: what is written then reaches it.
    const first = pair({ servername: "close.example", maxVersion, allowHalfOpen: true });
    await secured(first.client);
    const answer = all(first.client);
    first.client.end("request");
    await first.server.finished;
    first.server.end.write(Buffer.from("response"));
    first.server.end.finish();
    first.server.end.write(Buffer.from("no more"));
    assert.equal(`${await answer}`, "response");
    assert.equal(Buffer.concat(first.server.came).toString(), "request");
    first.server.end.close();

    // The page ends first.
    const second = pair({ servername: "close.example", maxVersion, allowHalfOpen: true });
    await secured(second.client);
    const ended = all(second.client);
    second.server.end.finish();
    assert.equal(`${await ended}`, "");
    second.client.end("late");
    await second.server.finished;
    assert.equal(Buffer.concat(second.server.came).toString(), "late");
    second.server.end.close();
  }
  // Written and finished before the handshake is over, both wait for it.
  const early = pair({ servername: "close.example" });
  early.server.end.write(Buffer.from("early"));
  early.server.end.finish();
  assert.equal(`${await all(early.client)}`, "early");
  early.server.end.close();
});

test("a closed end is not called, and does nothing", async () => {
  const called: string[] = [];
  const end = tls.open("192.0.2.1", {
    out: () => called.push("out"), came: () => called.push("came"),
    finished: () => called.push("finished"), failed: () => called.push("failed"),
  });
  end.close();
  end.take(Buffer.from("GET / HTTP/1.1\r\n\r\n"));
  end.write(Buffer.from("x"));
  end.finish();
  end.close();
  assert.deepEqual(called, []);
  // Closed as it is called: what else came of the same bytes is not told.
  const { client, server } = pair({ servername: "close.example" }, {
    came: (_bytes, { end }) => end.close(),
  });
  await secured(client);
  client.end("one");
  await new Promise((resolve) => setTimeout(resolve, 50));
  assert.equal(server.came.length, 1);
  client.destroy();
});

test("a client that does not trust the authority", async () => {
  const { client, server } = pair({ servername: "distrust.example", ca: new Tls(module).authority });
  await assert.rejects(secured(client), /unable to verify|self.signed|certificate signature failure/i);
  assert.equal(server.came.length, 0);
  server.end.close();
});

test("what is not TLS ends the connection and says so", async () => {
  for (const [bytes, why] of [
    ["GET / HTTP/1.1\r\nHost: plain.example\r\n\r\n", /not TLS/],
    ["SSH-2.0-OpenSSH_9.6\r\n", /not TLS/],
  ] as const) {
    const told: string[] = [];
    const end = tls.open("192.0.2.1", {
      out: () => {}, came: () => assert.fail(), finished: () => assert.fail(), failed: (words) => told.push(words),
    });
    end.take(Buffer.from(bytes));
    end.take(Buffer.from(bytes));
    end.write(Buffer.from("too late"));
    assert.equal(told.length, 1);
    assert.match(told[0], why);
    end.close();
  }
});

test("random and damaged input ends its own connection and no other", { timeout: 120_000 }, async () => {
  // What a client of each version says until it has its answer, to be damaged.
  const sessions: Buffer[][] = [];
  for (const maxVersion of ["TLSv1.3", "TLSv1.2"] as const) {
    const said: Buffer[] = [];
    const { client, server } = pair({ servername: "damaged.example", maxVersion }, answering("pong"));
    const take = server.end.take.bind(server.end);
    server.end.take = (bytes) => (said.push(Buffer.from(bytes)), take(bytes));
    await secured(client);
    const answer = all(client);
    client.write("ping");
    await answer;
    client.end();
    await server.finished;
    server.end.close();
    sessions.push(said);
  }

  const kept = pair({ servername: "kept.example" }, { came: (bytes, { end }) => end.write(bytes) });
  await secured(kept.client);
  const stillThere = () => new Promise<string>((resolve) => {
    kept.client.once("data", (part) => resolve(`${part}`)).write("still");
  });

  const rounds = () => {
    const next = numbers(7);
    const quiet: TlsEvents = { out: () => {}, came: () => {}, finished: () => {}, failed: () => {} };
    let cases = 0;
    const takes = (parts: Uint8Array[]) => {
      const end = tls.open("192.0.2.1", quiet);
      for (const part of parts) cut(next, part, (piece) => end.take(piece));
      if (next(2)) end.write(Buffer.from("x")), end.finish();
      end.close();
      ++cases;
    };
    // Noise, and noise that begins as a record does.
    for (let round = 0; round < 1000; ++round) takes([some(next, next(3000))]);
    for (let round = 0; round < 1000; ++round) {
      const body = some(next, next(2000)), type = 20 + next(4), length = next(8) ? body.length : next(65536);
      const head = Buffer.from([type, 3, next(4), length >> 8, length & 255]);
      if (type === 22 && next(2)) body[0] = 1;
      takes([head, body, head, body]);
    }
    // A client's own bytes with some changed, some gone, some twice, and cut short.
    for (const said of sessions)
      for (let round = 0; round < 1200; ++round) {
        const parts = said.map((part) => Buffer.from(part)), which = next(parts.length);
        const part = parts[which];
        switch (next(5)) {
          case 0: for (let times = 1 + next(4); times; --times) part[next(part.length)] ^= 1 << next(8); break;
          case 1: for (let times = 1 + next(4); times; --times) part[next(Math.min(part.length, 80))] = next(256); break;
          case 2: parts[which] = part.subarray(0, next(part.length)); break;
          case 3: parts.splice(which, 1); break;
          case 4: parts.splice(which, 0, part); break;
        }
        takes(parts);
      }
    return cases;
  };
  assert.equal(rounds(), 4400);
  assert.equal(await stillThere(), "still");
  const size = tls.size;
  rounds();
  assert.equal(tls.size, size, "the same cases again take no more memory");
  assert.equal(await stillThere(), "still");
  assert.equal((await speaks({ servername: "after.example" })).protocol, "TLSv1.3");
  kept.server.end.close();
  kept.client.destroy();
});

test("where there is no memory a connection is refused, and the others go on", { timeout: 120_000 }, async () => {
  const own = new Tls(module), ends: TlsEnd[] = [];
  const quiet: TlsEvents = { out: () => {}, came: () => {}, finished: () => {}, failed: () => {} };
  const kept = pair({ servername: "kept.example" }, { from: own, came: (bytes, { end }) => end.write(bytes) });
  await secured(kept.client);
  assert.throws(() => {
    for (;;) ends.push(own.open("192.0.2.1", quiet));
  }, /no memory for another connection/);
  assert.ok(ends.length > 1000 && own.size <= 256 * 2 ** 20, `${ends.length} connections, ${own.size} bytes`);
  // What is left may do for another handshake or not: either way it is that connection's matter alone.
  ends.pop()!.close();
  const last = pair({ servername: "last.example" }, { from: own });
  const outcome = await Promise.race([secured(last.client).then(() => "secured"), last.server.failed]);
  assert.match(outcome, /secured|no memory|no certificate can be made|failed/);
  last.server.end.close();
  last.client.destroy();
  assert.equal(await new Promise((resolve) => kept.client.once("data", (part) => resolve(`${part}`)).write("on")), "on");
  for (const end of ends) end.close();
  const { client, server } = pair({ servername: "again.example" }, { from: own });
  await secured(client);
  server.end.close();
  client.destroy();
  kept.server.end.close();
  kept.client.destroy();
});

// --- Readers that check more strictly than Node does, over a socket where this machine has them. ---

const work = await mkdtemp(join(tmpdir(), "openkal-tls-"));
after(() => rm(work, { recursive: true, force: true }));
const trusted = join(work, "authority.pem");
await writeFile(trusted, tls.authority);

/** A port at which each connection is an end of the module's that answers one request; and what failed there. */
async function listening() {
  const why: string[] = [];
  const server = createServer((socket) => {
    const end = tls.open("127.0.0.1", {
      out: (bytes) => socket.write(bytes),
      came: () => {
        end.write(Buffer.from("HTTP/1.1 200 OK\r\nContent-Length: 5\r\nConnection: close\r\n\r\nhello"));
        end.finish();
        socket.end();
      },
      finished: () => {},
      failed: (words) => (why.push(words), socket.end()),
    });
    socket.on("data", (bytes) => end.take(bytes)).on("close", () => end.close()).on("error", () => {});
  });
  await new Promise<void>((resolve) => server.listen(0, "127.0.0.1", resolve));
  after(() => server.close());
  return { port: (server.address() as { port: number }).port, why };
}

/** Runs a program of this machine: what it said and how it ended, or nothing where it is not there. */
const run = (program: string, args: string[], input = "") =>
  new Promise<{ code: number; said: string } | undefined>((resolve) => {
    const child = execFile(program, args, { timeout: 30_000 }, (error, stdout, stderr) => {
      if (error?.code === "ENOENT") return resolve(undefined);
      resolve({ code: error ? Number(error.code ?? 1) : 0, said: stdout + stderr });
    });
    child.stdin?.on("error", () => {});
    child.stdin?.end(input);
  });

test("OpenSSL's client, strictly", async (context) => {
  // Apple's openssl is LibreSSL, which has not these words.
  const version = await run("openssl", ["version"]);
  if (!version?.said.startsWith("OpenSSL ")) return context.skip("no openssl of OpenSSL's");
  const { port, why } = await listening();
  const request = "GET / HTTP/1.1\r\nHost: strict.example\r\n\r\n";
  const args = (...more: string[]) =>
    ["s_client", "-connect", `127.0.0.1:${port}`, "-verify_return_error", "-x509_strict", "-ign_eof", ...more];
  for (const version of ["-tls1_3", "-tls1_2"]) {
    const told = (await run("openssl", args(version, "-CAfile", trusted, "-servername", "strict.example",
      "-verify_hostname", "strict.example"), request))!;
    assert.equal(told.code, 0, told.said);
    assert.match(told.said, /Verify return code: 0/);
    assert.match(told.said, /hello/);
    const unnamed = await run("openssl", args(version, "-CAfile", trusted, "-noservername", "-verify_ip", "127.0.0.1"), request);
    assert.equal(unnamed!.code, 0, unnamed!.said);
    assert.match(unnamed!.said, /hello/);
  }
  assert.deepEqual(why, []);
  // One that does not trust the authority says so by an alert.
  const told = await run("openssl", args("-servername", "strict.example"), request);
  assert.notEqual(told!.code, 0);
  assert.match(why.join(), /alert \(48, it does not trust the authority\)/);
});

test("curl", async (context) => {
  const { port, why } = await listening();
  const args = ["-sS", "--noproxy", "*", "--resolve", `curl.example:${port}:127.0.0.1`, `https://curl.example:${port}/`];
  const told = await run("curl", ["--cacert", trusted, ...args]);
  if (!told) return context.skip("no curl");
  assert.equal(told.said, "hello");
  const distrusting = await run("curl", args);
  assert.equal(distrusting!.code, 60, distrusting!.said);
  assert.match(why.join(), /alert/);
});

test("Python's ssl, which is strict from 3.13 on", async (context) => {
  const { port, why } = await listening();
  const script = `
import socket, ssl, sys
if not ssl.HAS_TLSv1_3:
    raise SystemExit(77)
context = ssl.create_default_context(cafile=sys.argv[1])
context.verify_flags |= ssl.VERIFY_X509_STRICT
for name in ("python.example", "127.0.0.1"):
    with context.wrap_socket(socket.create_connection(("127.0.0.1", int(sys.argv[2]))), server_hostname=name) as s:
        s.sendall(b"GET / HTTP/1.1\\r\\n\\r\\n")
        said = b""
        while part := s.recv(4096):
            said += part
        print(s.version(), said.decode().split("\\r\\n\\r\\n")[1])
`;
  const told = await run("python3", ["-I", "-c", script, trusted, `${port}`]);
  if (!told || told.code === 77) return context.skip("no python3 with TLS 1.3");
  assert.equal(told.said, "TLSv1.3 hello\nTLSv1.3 hello\n", told.said);
  assert.deepEqual(why, []);
});
