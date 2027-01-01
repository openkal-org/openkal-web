// Between a request of a program and `fetch': what of it goes along, what of the answer the program is told, and
// what is said where nothing could be read.
import { field, type Request, words } from "./http-requests.ts";

/**
 * Fields of a request that a page does not pass on. Some describe the program or this hop of the way; some a page may
 * not set (the "forbidden request-headers" of the Fetch standard, which a browser drops without a word). A cookie
 * cannot be sent by a page at all.
 */
const kLeftOut = new Set([
  "host", "connection", "keep-alive", "te", "trailer", "transfer-encoding", "content-length", "upgrade",
  "upgrade-insecure-requests", "user-agent", "accept-encoding", "priority", "expect",
  "accept-charset", "access-control-request-headers", "access-control-request-method", "cookie", "cookie2",
  "date", "dnt", "origin", "referer", "set-cookie", "via",
]);

/**
 * Of a request that reads (GET, HEAD), these are left out too: the conditions save time and nothing else and cost a
 * preflight, and how the browser's cache is to be used is said by `cache'. Of one that writes they mean something:
 * `if-none-match: *' keeps it from writing over what is there, and `cache-control' may be stored with the content.
 */
const kLeftOutOfReading = new Set(["if-none-match", "if-modified-since", "cache-control", "pragma"]);

export interface Towards {
  headers: [string, string][];
  cache: RequestCache | undefined;
  /** What of it the site has to allow before it is sent (a preflight). */
  asks: string[];
}

export function towards(request: Request): Towards {
  const hop = new Set(words(field(request, "connection")));
  const isReading = /^(GET|HEAD)$/i.test(request.method);
  const headers = request.fields.filter(([name]) =>
    !kLeftOut.has(name) && !(isReading && kLeftOutOfReading.has(name)) && !hop.has(name) &&
    !name.startsWith("proxy-") && !name.startsWith("sec-"));
  const control = isReading ? words(`${field(request, "cache-control") ?? ""},${field(request, "pragma") ?? ""}`) : [];
  const cache = control.includes("no-cache") || control.includes("no-store") ? "no-store"
    : control.includes("max-age=0") ? "no-cache" : undefined;
  const asks = /^(GET|HEAD|POST)$/i.test(request.method) ? [] : [request.method];
  asks.push(...new Set(headers.filter(([name, value]) => !isSafelisted(name, value)).map(([name]) => name)));
  return { headers, cache, asks };
}

// Bytes that keep a value from being safelisted: controls but the tab, and `"():<>?@[\]{}' and DEL.
const kUnsafe = /[\x00-\x08\x0a-\x1f"():<>?@[\\\]{}\x7f]/;

/**
 * The Fetch standard's "CORS-safelisted request-header": these a page may send to another site without asking it first.
 * Every other name makes the browser ask (a preflight, `OPTIONS'), as does a method but GET, HEAD and POST; a site
 * that does not answer that is not read. So `authorization', `git-protocol', `x-…' and a `content-type' such as
 * `application/json' or git's make a preflight. (The standard also bounds all safelisted values to 1024 bytes
 * together, which is not counted here.)
 */
function isSafelisted(name: string, value: string): boolean {
  if (value.length > 128) return false;
  switch (name) {
    case "accept": return !kUnsafe.test(value);
    case "accept-language":
    case "content-language": return /^[0-9A-Za-z *,\-.;=]*$/.test(value);
    case "content-type": return !kUnsafe.test(value) &&
      /^(application\/x-www-form-urlencoded|multipart\/form-data|text\/plain)[ \t]*(;|$)/i.test(value);
    case "range": return /^bytes=[0-9]+-[0-9]*$/.test(value);
    default: return false;
  }
}

/**
 * Fields of an answer that are not the program's: those of this hop, and those that describe a body in the coding the
 * browser already took off. Which coding that was cannot always be read, so no length of a body is passed on either.
 */
const kOfTheWay = new Set([
  "connection", "keep-alive", "proxy-authenticate", "proxy-connection", "te", "trailer", "transfer-encoding",
  "upgrade", "content-length", "content-encoding", "alt-svc",
]);

export const answerFields = (headers: Headers): [string, string][] =>
  [...headers].filter(([name]) => !kOfTheWay.has(name));

/**
 * The length a HEAD may say, where it is known to be that of the content: all fields of the answer can be read and none
 * names a coding. Of another site's answer a page reads `content-length' and not `content-encoding', and a browser
 * takes codings: the length may be that of the coded bytes. A length that is wrong is believed (a download is cut
 * short, or taken to be damaged); one that is missing is merely not known.
 */
export function headLength(response: Response): string | undefined {
  if (response.type === "cors" || response.headers.has("content-encoding")) return undefined;
  return response.headers.get("content-length") ?? undefined;
}

/**
 * The `content-range' of a part, where a page cannot read the server's: made of the one range that was asked for and
 * the length of what came, which a browser asks without coding where a range is asked. The first byte is then the
 * one asked for and the last follows from the length; the whole size is not known (`*'). Of the last so many bytes of
 * a file the first is not known.
 */
export function partOf(range: string | undefined, length: string | null): string | undefined {
  const asked = /^bytes=([0-9]+)-([0-9]*)$/.exec(range ?? "");
  if (!asked || !length || !/^[0-9]+$/.test(length) || Number(length) === 0) return undefined;
  const first = Number(asked[1]), last = first + Number(length) - 1;
  if (asked[2] && last > Number(asked[2])) return undefined;
  return `bytes ${first}-${last}/*`;
}

const kReasons: Record<number, string> = {
  100: "Continue", 200: "OK", 201: "Created", 202: "Accepted", 204: "No Content", 206: "Partial Content",
  301: "Moved Permanently", 302: "Found", 304: "Not Modified", 400: "Bad Request", 401: "Unauthorized",
  403: "Forbidden", 404: "Not Found", 405: "Method Not Allowed", 408: "Request Timeout", 409: "Conflict",
  413: "Content Too Large", 416: "Range Not Satisfiable", 417: "Expectation Failed", 429: "Too Many Requests",
  431: "Request Header Fields Too Large", 500: "Internal Server Error", 501: "Not Implemented", 502: "Bad Gateway",
  503: "Service Unavailable", 504: "Gateway Timeout", 505: "HTTP Version Not Supported",
};

/** The head of an answer, one byte for each character. An answer over HTTP/2 has no reason of its own. */
export function headOf(status: number, reason: string, fields: [string, string][]): Uint8Array {
  const lines = [`HTTP/1.1 ${status} ${reason || (kReasons[status] ?? "")}`, ...fields.map(([name, value]) => `${name}: ${value}`)];
  return Uint8Array.from(`${lines.join("\r\n")}\r\n\r\n`, (character) => character.charCodeAt(0));
}

/** What a program is told where `fetch' failed: what was asked for, and as much of why as there is to know. */
export function unread(url: string, error: unknown, asks: string[], advice: string | undefined): string {
  const cause = error instanceof Error ? (error.cause instanceof Error ? error.cause.message : error.message) : `${error}`;
  const lines = [`This page could not read ${url}`];
  if (globalThis.navigator?.onLine === false) lines.push("There is no network.");
  else if (url.startsWith("http:") && globalThis.origin?.startsWith("https:"))
    lines.push("A page that came over https may not read an address of http; it was asked for over https, which failed.");
  else lines.push(`The browser says no more than that it failed (${cause}): the site does not let pages of other ` +
    "sites read it, or it is not there, or the connection broke.");
  if (asks.length) lines.push(`It was asked with ${asks.join(", ")}, which a site has to allow before it is sent.`);
  if (advice) lines.push(advice);
  return `${lines.join("\n")}\n`;
}
