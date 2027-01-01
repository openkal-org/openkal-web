// The page as its programs' network (docs/spec/network.md). A page has no sockets, but it may read what other sites let it
// read: so it answers itself who asks for a name, takes the connections that programs make to ports 80 and 443, ends the
// encryption of the second, and answers the requests in them with what `fetch' brings. Programs are as they are anywhere.
import { kDatagram, type Address, type Exit, type Ways } from "./carrier.ts";
import { HttpEnd } from "./http.ts";
import { kServer, Names } from "./names.ts";
import { Tls, type TlsEnd } from "./tls.ts";

export interface PageNetworkOptions {
  /** The page's end of TLS, compiled: `tls.wasm' (modules/tls). Without it there are no connections to port 443. */
  tls?: WebAssembly.Module;
  /**
   * Addresses that are read at another place, where the page has them: of files that their own site lets no page read. One
   * that ends in `/' is for all beneath it.
   */
  instead?: Record<string, string>;
  /** What a program is told of an address that no page may read, beside the reason: where a person can change that. */
  advice?: string;
}

/** `kal_err_not_found': nobody listens there. */
const kNobody = 9;
const kHttp = 80, kHttps = 443, kNames = 53;
/** Milliseconds for which a site that was reached is taken to be there. */
const kStillThere = 60_000;

interface Connection {
  http: HttpEnd;
  tls?: TlsEnd;
  /** Of what was given to the program: up to where, and how much of it HTTP said. */
  given: { upTo: number; said: number }[];
  sent: number;
  taken: number;
}

export class PageNetwork implements Exit {
  /** Whoever is asked for names. */
  readonly servers = [kServer];
  readonly #ways: Ways;
  readonly #names = new Names();
  readonly #options: PageNetworkOptions;
  readonly #tls?: Tls;
  readonly #beneath: [string, string][];
  readonly #connections = new Map<number, Connection>();
  readonly #reached = new Map<string, { sign: Promise<void>; until: number }>();

  constructor(options: PageNetworkOptions, ways: Ways) {
    this.#options = options;
    this.#ways = ways;
    if (options.tls) this.#tls = new Tls(options.tls);
    this.#beneath = Object.entries(options.instead ?? {}).filter(([from]) => from.endsWith("/")).sort(([a], [b]) => b.length - a.length);
  }

  /** The certificate that programs are to trust beside those they know: the page made it, and its key is in this memory alone. */
  get authority(): string | undefined {
    return this.#tls?.authority;
  }

  // What is answered is answered later: whoever asks is in the midst of something.
  open(number: number, kind: number, to: Address) {
    if (kind === kDatagram) return;
    const name = this.#names.at(to.bytes) ?? textOf(to.bytes), isSecret = to.port === kHttps;
    const local = { bytes: new Uint8Array(to.bytes.length), port: 0 };
    if (to.port !== kHttp && !(isSecret && this.#tls)) return queueMicrotask(() => this.#ways.opened(number, kNobody, local));
    const out = (bytes: Uint8Array) => {
      connection.sent += bytes.length;
      this.#ways.came(number, bytes);
    };
    const http = new HttpEnd({
      scheme: isSecret ? "https" : "http", host: () => connection.tls?.host ?? name,
      instead: (address) => this.#placeOf(address), advice: this.#options.advice,
    }, {
      out: (bytes) => {
        if (connection.tls) connection.tls.write(bytes);
        else out(bytes);
        connection.given.push({ upTo: connection.sent, said: bytes.length });
      },
      // An end that TLS did not say is how a program sees that not all of it came.
      over: (isBroken) => {
        if (!isBroken) connection.tls?.finish();
        this.#ways.finished(number);
      },
    });
    const connection: Connection = { http, given: [], sent: 0, taken: 0 };
    this.#connections.set(number, connection);
    if (isSecret)
      try {
        connection.tls = this.#tls!.open(name, {
          out, came: (bytes) => http.take(bytes), finished: () => http.finished(),
          failed: () => {
            http.close();
            this.#ways.finished(number);
          },
        });
      } catch {
        this.#connections.delete(number);
        http.close();
        return queueMicrotask(() => this.#ways.opened(number, kNobody, local));
      }
    void this.#reach(`${isSecret ? "https" : "http"}://${name}/`).then(() => {
      if (this.#connections.get(number) === connection) this.#ways.opened(number, 0, local);
    });
  }

  /**
   * Once a site gave a sign of itself. Programs choose among sites by how soon they have a connection, and give one up that has
   * none: so it is open once there is somebody, and not before. A page is not told whether it was an answer that the site lets
   * nobody read or none at all, so either is taken for a sign; the request itself then tells.
   */
  #reach(site: string): Promise<void> {
    // What the page has itself is there.
    if (Object.keys(this.#options.instead ?? {}).some((from) => from.startsWith(site))) return Promise.resolve();
    const known = this.#reached.get(site);
    if (known && Date.now() < known.until) return known.sign;
    // The first answer, wherever it points to.
    const asked = { method: "HEAD", redirect: "manual", credentials: "omit", cache: "no-store", referrerPolicy: "no-referrer" } as const;
    const reached = { until: Infinity, sign: fetch(this.#placeOf(site), asked).then(() => {}, () => {}) };
    this.#reached.set(site, reached);
    void reached.sign.then(() => void (reached.until = Date.now() + kStillThere));
    return reached.sign;
  }

  bytes(number: number, bytes: Uint8Array) {
    const own = bytes.slice();
    queueMicrotask(() => {
      const connection = this.#connections.get(number);
      if (!connection) return;
      (connection.tls ?? connection.http).take(own);
      this.#ways.room(number, own.length);
    });
  }

  finish(number: number) {
    queueMicrotask(() => this.#connections.get(number)?.http.finished());
  }

  /** The program took so many bytes, of what may be encrypted: HTTP hears of those it said. */
  room(number: number, bytes: number) {
    const connection = this.#connections.get(number);
    if (!connection) return;
    connection.taken += bytes;
    let said = 0;
    while (connection.given.length && connection.given[0].upTo <= connection.taken) said += connection.given.shift()!.said;
    if (said) connection.http.room(said);
  }

  close(number: number) {
    const connection = this.#connections.get(number);
    if (!this.#connections.delete(number)) return;
    connection!.http.close();
    connection!.tls?.close();
  }

  letter(number: number, bytes: Uint8Array, to: Address) {
    // A copy, for what the kernel has is shared memory, which not every browser reads text of.
    const answer = to.port === kNames ? this.#names.answer(bytes.slice()) : undefined;
    if (answer) queueMicrotask(() => this.#ways.letter(number, answer, to));
  }

  /** Where an address is read: where the options say, or where it is. */
  #placeOf(address: string): string {
    const { instead } = this.#options;
    if (instead && Object.hasOwn(instead, address)) return instead[address];
    const found = this.#beneath.find(([from]) => address.startsWith(from));
    if (found) return found[1] + address.slice(found[0].length);
    // A page that came over https is let read nothing over http. Most sites have the same at both.
    return globalThis.origin?.startsWith("https:") ? address.replace(/^http:/, "https:") : address;
  }
}

/** An address as a name of its own has it in an address of the web. */
function textOf(bytes: Uint8Array): string {
  if (bytes.length === 4) return bytes.join(".");
  const words = Array.from({ length: 8 }, (_, at) => (bytes[2 * at] * 256 + bytes[2 * at + 1]).toString(16));
  return `[${words.join(":")}]`;
}
