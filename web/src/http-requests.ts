// A program's requests, read from bytes that are cut anywhere: HTTP/1.1 and 1.0 (RFC 9112).

/** How long the head of a request may be, and so any line between the parts of a body. */
export const kMostHead = 65536;
/**
 * A body is kept in blocks of this size, however it came; so many of them are made a `Blob' at once, whose bytes a
 * browser keeps where it likes, and the blocks are let go.
 */
const kBlock = 65536, kBlocks = 256;

export interface Request {
  method: string;
  /** As the request line has it: a path, or a whole address. */
  target: string;
  /** HTTP/1.0: no chunks, and the connection ends unless the request asks it to stay. */
  isOld: boolean;
  /** Names in small letters, values with one character for each byte, in the order they came in. */
  fields: [string, string][];
  /** The connection is to stay for another request. */
  stays: boolean;
  body: Blob | undefined;
}

/** What cannot be read is answered so, and nothing after it is read. */
export interface Refusal {
  status: number;
  why: string;
}

/** The program waits to be told that its body is wanted. */
export const kWaits = Symbol("waits");

/** The values of a field, joined as a list is; nothing where it is not there. */
export function field(request: Request, name: string): string | undefined {
  const values = request.fields.filter(([each]) => each === name).map(([, value]) => value);
  return values.length ? values.join(", ") : undefined;
}

/** The words of a list, in small letters. */
export const words = (list: string | undefined) =>
  list?.split(",").map((word) => word.trim().toLowerCase()).filter(Boolean) ?? [];

const kToken = "[!#$%&'*+.^_`|~0-9A-Za-z-]+";
const kRequestLine = new RegExp(`^(${kToken}) ([!-~\\x80-\\xff]+) HTTP/([0-9])\\.([0-9])$`);
const kField = new RegExp(`^(${kToken}):[ \\t]*([\\t -~\\x80-\\xff]*?)[ \\t]*$`);
const kTokenByte = new RegExp(`^${kToken}$`);

const refused = (status: number, why: string): Refusal => ({ status, why });
const kTooLong = refused(431, "the head of the request is longer than 64 KB");

/** One character for each byte. `TextDecoder' has no such encoding: its latin1 is windows-1252. */
export function textOf(bytes: Uint8Array): string {
  let text = "";
  for (let at = 0; at < bytes.length; at += 8192) text += String.fromCharCode(...bytes.subarray(at, at + 8192));
  return text;
}

export class Requests {
  readonly #most: number;
  /** What came and was not read. */
  #input: Uint8Array[] = [];
  #held = 0;
  /** The parts of a line that did not end yet. */
  #line: Uint8Array[] = [];
  #lineSize = 0;
  #lines: string[] = [];
  #headSize = 0;
  #state: "head" | "length" | "size" | "data" | "data-end" | "trailers" = "head";
  #request!: Request;
  /** Bytes still to come of the body, or of a chunk of it. */
  #left = 0;
  #blocks: Uint8Array<ArrayBuffer>[] = [];
  #blobs: Blob[] = [];
  #bodySize = 0;

  /** `most' is the longest body that is read. */
  constructor(most: number) {
    this.#most = most;
  }

  add(bytes: Uint8Array) {
    if (!bytes.length) return;
    this.#input.push(new Uint8Array(bytes));
    this.#held += bytes.length;
  }

  /** How much came and was not read. */
  get held(): number {
    return this.#held;
  }

  drop() {
    this.#input = [];
    this.#line = [];
    this.#blocks = [];
    this.#blobs = [];
    this.#held = this.#lineSize = this.#bodySize = 0;
  }

  /** The next request, once it is whole; nothing while more has to come. */
  next(): Request | Refusal | typeof kWaits | undefined {
    for (;;) {
      if (this.#state === "length" || this.#state === "data") {
        while (this.#left && this.#held) this.#keep(this.#read(this.#left));
        if (this.#left) return undefined;
        if (this.#state === "length") return this.#whole();
        this.#state = "data-end";
        continue;
      }
      // What is no request is known by its first byte, without waiting for a line of it: TLS, for one.
      if (this.#state === "head" && !this.#lines.length && !this.#lineSize && this.#held) {
        const first = String.fromCharCode(this.#input[0][0]);
        if (first !== "\r" && first !== "\n" && !kTokenByte.test(first)) return refused(400, "this is no HTTP request");
      }
      const line = this.#nextLine();
      if (line === undefined) return undefined;
      if (line === null) return kTooLong;
      switch (this.#state) {
        case "head": {
          if ((this.#headSize += line.length + 2) > kMostHead) return kTooLong;
          // Empty lines before a request are passed over.
          if (line === "" && !this.#lines.length) continue;
          if (line !== "") {
            if (!this.#lines.length && !kRequestLine.test(line)) return refused(400, "this is no HTTP request");
            this.#lines.push(line);
            continue;
          }
          const begun = this.#begin();
          if (begun) return begun;
          continue;
        }
        case "size": {
          const size = /^([0-9A-Fa-f]{1,12})[ \t]*(?:;.*)?$/.exec(line);
          if (!size) return refused(400, "a chunk of the body has no size");
          this.#left = parseInt(size[1], 16);
          if (this.#bodySize + this.#left > this.#most) return this.#tooMuch();
          this.#state = this.#left ? "data" : "trailers";
          continue;
        }
        case "data-end":
          if (line !== "") return refused(400, "a chunk of the body is longer than its size says");
          this.#state = "size";
          continue;
        case "trailers":
          if ((this.#headSize += line.length + 2) > kMostHead) return kTooLong;
          if (line === "") return this.#whole();
      }
    }
  }

  // The head is whole: what the request is, and how its body ends.
  #begin(): Request | Refusal | typeof kWaits | undefined {
    const [, method, target, major, minor] = kRequestLine.exec(this.#lines[0])!;
    if (major !== "1") return refused(505, "only HTTP/1.1 and 1.0 are spoken here");
    const fields: [string, string][] = [];
    for (const line of this.#lines.slice(1)) {
      const parts = kField.exec(line);
      if (!parts) return refused(400, "a line of the head is no field");
      fields.push([parts[1].toLowerCase(), parts[2]]);
    }
    const isOld = minor === "0";
    const request: Request = this.#request = { method, target, isOld, fields, stays: false, body: undefined };
    const connection = words(field(request, "connection"));
    request.stays = isOld ? connection.includes("keep-alive") : !connection.includes("close");
    if (fields.filter(([name]) => name === "host").length > 1) return refused(400, "two hosts are named");

    const codings = words(field(request, "transfer-encoding"));
    const lengths = new Set(words(field(request, "content-length")));
    if (codings.length) {
      // With both, two readers could take the body to end at two places.
      if (isOld || lengths.size) return refused(400, "where the body ends is said twice");
      if (codings.length !== 1 || codings[0] !== "chunked") return refused(501, "the body is coded in a way not known here");
      this.#state = "size";
    } else {
      const [length = "0"] = lengths;
      if (lengths.size > 1 || !/^[0-9]+$/.test(length)) return refused(400, "the length of the body is not one number");
      this.#left = Number(length);
      if (this.#left > this.#most) return this.#tooMuch();
      if (!this.#left) return this.#whole();
      this.#state = "length";
    }
    const expects = words(field(request, "expect"));
    if (isOld || !expects.length) return undefined;
    return expects.every((each) => each === "100-continue") ? kWaits : refused(417, "what is expected is not known here");
  }

  #tooMuch(): Refusal {
    return refused(413, `the body is longer than the ${this.#most} bytes a page takes`);
  }

  #whole(): Request {
    if (this.#bodySize) {
      const end = this.#bodySize % kBlock;
      if (end) this.#blocks.push(this.#blocks.pop()!.subarray(0, end));
      this.#request.body = new Blob([...this.#blobs, ...this.#blocks]);
    }
    this.#blocks = [];
    this.#blobs = [];
    this.#bodySize = this.#headSize = 0;
    this.#lines = [];
    this.#state = "head";
    return this.#request;
  }

  // Up to so many of the bytes that are held, from one of the pieces they came in.
  #read(most: number): Uint8Array {
    const first = this.#input[0];
    const part = first.subarray(0, most);
    if (part.length === first.length) this.#input.shift();
    else this.#input[0] = first.subarray(part.length);
    this.#held -= part.length;
    return part;
  }

  #keep(part: Uint8Array) {
    this.#left -= part.length;
    for (let done = 0; done < part.length; ) {
      const at = this.#bodySize % kBlock;
      if (at === 0) {
        if (this.#blocks.length === kBlocks) this.#blobs.push(new Blob(this.#blocks.splice(0)));
        this.#blocks.push(new Uint8Array(kBlock));
      }
      const some = part.subarray(done, done + kBlock - at);
      this.#blocks.at(-1)!.set(some, at);
      done += some.length;
      this.#bodySize += some.length;
    }
  }

  // A line without its end; nothing while it did not end, null where it is too long.
  #nextLine(): string | null | undefined {
    while (this.#held) {
      const at = this.#input[0].indexOf(10);
      const part = this.#read(at < 0 ? this.#input[0].length : at + 1);
      this.#line.push(part);
      if ((this.#lineSize += part.length) > kMostHead) return null;
      if (at < 0) continue;
      const line = this.#line.map(textOf).join("");
      this.#line = [];
      this.#lineSize = 0;
      return line.slice(0, line.endsWith("\r\n") ? -2 : -1);
    }
    return undefined;
  }
}
