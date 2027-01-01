// The HTTP end of the page's network: a program's requests are read of a connection, made by `fetch', and answered
// with what that brings. It is behind the TLS end (tls.ts), or behind a plain connection to port 80.
//
// One request is under way at a time: those that follow it wait unread, so the answers keep their order.
import { answerFields, headLength, headOf, partOf, towards, unread } from "./http-answers.ts";
import { field, kMostHead, kWaits, Requests, words, type Request } from "./http-requests.ts";

export interface HttpEvents {
  /** For the program. */
  out(bytes: Uint8Array): void;
  /**
   * Nothing more comes: the connection is to be closed once the program has what was given. An answer that broke off
   * (`isBroken') is to be closed so that the program sees it is not whole, where the connection can say that: without
   * close_notify in TLS, by a reset without. A chunked answer shows it by itself; one of HTTP/1.0 does not.
   */
  over(isBroken: boolean): void;
}

export interface HttpOptions {
  scheme: "http" | "https";
  /** The host for a request that names none: of TLS's SNI, or the address. */
  host: () => string;
  /** An address that is read in place of another one, where there is one: a page's own copy of a file. */
  instead?: (url: string) => string | undefined;
  /** What is said to the program where nothing could be read, beside the address: how it could be. */
  advice?: string;
  fetch?: typeof fetch;
  /** The longest body of a request; 512 MB where nothing is said. */
  longestBody?: number;
}

const kLongestBody = 512 * 2 ** 20;
/** How much may wait for the program to take it. */
const kAhead = 2 ** 20;
/** The longest piece that is given to the program at a time. */
const kPiece = 65536;

const kLineEnd = new Uint8Array([13, 10]);
const kLastChunk = new Uint8Array([48, 13, 10, 13, 10]);

export class HttpEnd {
  readonly #options: HttpOptions;
  readonly #to: HttpEvents;
  readonly #requests: Requests;
  readonly #longest: number;
  #isBusy = false;
  /** The program sends nothing more. */
  #isHeardOut = false;
  /** Nothing more is read or given. */
  #isOver = false;
  /** Bytes given that the program did not take. */
  #ahead = 0;
  #wake: (() => void) | undefined;
  #abort: AbortController | undefined;

  constructor(options: HttpOptions, to: HttpEvents) {
    this.#options = options;
    this.#to = to;
    this.#longest = options.longestBody ?? kLongestBody;
    this.#requests = new Requests(this.#longest);
  }

  /** From the program, cut anywhere. The bytes are the caller's again when this returns. */
  take(bytes: Uint8Array) {
    if (this.#isOver) return;
    this.#requests.add(bytes);
    void this.#go();
    // While an answer is under way what follows it waits; there is an end to how much may.
    if (this.#requests.held > this.#longest + kMostHead) this.#end(true);
  }

  /** The program sends nothing more; it still hears. */
  finished() {
    this.#isHeardOut = true;
    void this.#go();
  }

  /**
   * The program took so many of the bytes given to `out'. Where TLS is between, a caller that counts the encrypted bytes
   * says a little more than was given, which lets a little more be given ahead: about 1 MB of each GB.
   */
  room(bytes: number) {
    this.#ahead = Math.max(0, this.#ahead - bytes);
    if (this.#ahead < kAhead) this.#wake?.();
  }

  /** It is gone: what is under way is aborted. */
  close() {
    this.#isOver = true;
    this.#stop();
  }

  #stop() {
    this.#abort?.abort();
    this.#wake?.();
    this.#requests.drop();
  }

  #end(isBroken: boolean) {
    if (this.#isOver) return;
    this.#isOver = true;
    this.#stop();
    this.#to.over(isBroken);
  }

  async #go() {
    if (this.#isBusy) return;
    this.#isBusy = true;
    while (!this.#isOver) {
      const next = this.#requests.next();
      if (next === undefined) {
        if (this.#isHeardOut) this.#end(false);
        break;
      }
      if (next === kWaits) {
        await this.#give(headOf(100, "", []));
      } else if ("why" in next) {
        await this.#say(undefined, next.status, next.why);
      } else {
        await this.#answer(next);
      }
    }
    this.#isBusy = false;
  }

  /** Gives bytes to the program, once it is not too far behind. False where it is gone. */
  async #give(bytes: Uint8Array): Promise<boolean> {
    while (this.#ahead >= kAhead && !this.#isOver) await new Promise<void>((wake) => this.#wake = wake);
    if (this.#isOver) return false;
    this.#ahead += bytes.length;
    this.#to.out(bytes);
    return true;
  }

  /** An answer of the page's own. Without a request it is to what could not be read, and the connection ends. */
  async #say(request: Request | undefined, status: number, text: string, stays = request?.stays ?? false) {
    const body = new TextEncoder().encode(text.endsWith("\n") ? text : `${text}\n`);
    const fields: [string, string][] = [["content-type", "text/plain; charset=utf-8"], ["content-length", `${body.length}`]];
    if (!stays) fields.push(["connection", "close"]);
    else if (request!.isOld) fields.push(["connection", "keep-alive"]);
    if (await this.#give(headOf(status, "", fields)) && request?.method !== "HEAD") await this.#give(body);
    if (!stays) this.#end(false);
  }

  /** The address a request is for, where it names one that `fetch' could read. */
  #addressOf(request: Request): string | undefined {
    const { target } = request;
    let address = target;
    if (!/^https?:\/\//i.test(target)) {
      let host = field(request, "host") || this.#options.host();
      // Nothing in a host may end it early and begin a path, a name and a password, or a query; and where there
      // is none, the first part of the path would be taken for it.
      if (!target.startsWith("/") || !host || /[/\\?#@\s]/.test(host)) return undefined;
      // An address of IPv6 as a connection has it is without its brackets.
      if (!host.startsWith("[") && host.split(":").length > 2) host = `[${host}]`;
      address = `${this.#options.scheme}://${host}${target}`;
    }
    const url = URL.parse(address);
    return url && !url.username && !url.password ? url.href : undefined;
  }

  async #answer(request: Request) {
    const method = request.method.toUpperCase();
    if (words(field(request, "upgrade")).includes("websocket"))
      return this.#say(request, 501, "This page's network has no WebSocket for programs yet.", false);
    if (method === "CONNECT") return this.#say(request, 501, "This page is no proxy.", false);
    if (method === "TRACE" || method === "TRACK") return this.#say(request, 501, `A page cannot send ${method}.`);
    if (request.body && (method === "GET" || method === "HEAD"))
      return this.#say(request, 501, `A page cannot send a body with ${method}.`);
    const url = this.#addressOf(request);
    if (!url) return this.#say(request, 400, "The request names no address a page could read.");

    const { headers, cache, asks } = towards(request);
    const abort = this.#abort = new AbortController();
    const read = this.#options.instead?.(url) ?? url;
    let response: Response;
    try {
      response = await (this.#options.fetch ?? fetch)(read, {
        method: request.method, headers, body: request.body, cache, signal: abort.signal,
        mode: "cors", credentials: "omit", redirect: "follow", referrerPolicy: "no-referrer",
      });
    } catch (error) {
      if (this.#isOver) return;
      return this.#say(request, 502, unread(url, error, asks, this.#options.advice));
    }
    await this.#relay(request, url, response);
  }

  async #relay(request: Request, url: string, response: Response) {
    const { status } = response;
    const fields = answerFields(response.headers);
    const range = field(request, "range");
    // A part of several ranges says which each is in its body.
    if (status === 206 && range && !response.headers.has("content-range") &&
        !response.headers.get("content-type")?.startsWith("multipart/")) {
      const part = partOf(range, response.headers.get("content-length"));
      if (!part) {
        void response.body?.cancel().catch(() => {});
        return this.#say(request, 502, `The server gave a part of ${url}, and this page cannot read which: ` +
          `the site does not let it. Asking without "Range: ${range}" gives all of it.`);
      }
      fields.push(["content-range", part]);
    }

    const isBodiless = request.method.toUpperCase() === "HEAD" || status === 204 || status === 304;
    const reader = isBodiless ? undefined : response.body?.getReader();
    // How the program knows where the body ends: by chunks, or in HTTP/1.0 by the end of the connection.
    const isChunked = !!reader && !request.isOld;
    const stays = request.stays && !(reader && request.isOld);
    if (isChunked) fields.push(["transfer-encoding", "chunked"]);
    else if (request.method.toUpperCase() === "HEAD") {
      const length = headLength(response);
      if (length !== undefined) fields.push(["content-length", length]);
    } else if (!reader && !isBodiless) fields.push(["content-length", "0"]);
    if (!stays) fields.push(["connection", "close"]);
    else if (request.isOld) fields.push(["connection", "keep-alive"]);
    if (isBodiless) void response.body?.cancel().catch(() => {});
    let isGiven = await this.#give(headOf(status, response.statusText, fields));

    while (reader && isGiven) {
      let part: ReadableStreamReadResult<Uint8Array>;
      try {
        part = await reader.read();
      } catch {
        return this.#end(true);
      }
      if (part.done) break;
      // A chunk of no bytes would end the body.
      for (let at = 0; at < part.value.length && isGiven; at += kPiece)
        isGiven = await this.#give(isChunked ? chunk(part.value.subarray(at, at + kPiece)) : part.value.slice(at, at + kPiece));
    }
    if (!isGiven) return void reader?.cancel().catch(() => {});
    if (isChunked) await this.#give(kLastChunk);
    if (!stays) this.#end(false);
  }
}

/** Bytes as a chunk of a body: their number, them, and an end of line. */
function chunk(bytes: Uint8Array): Uint8Array {
  const head = new TextEncoder().encode(`${bytes.length.toString(16)}\r\n`);
  const whole = new Uint8Array(head.length + bytes.length + kLineEnd.length);
  whole.set(head);
  whole.set(bytes, head.length);
  whole.set(kLineEnd, head.length + bytes.length);
  return whole;
}
