// The files of the page, put into the machine part by part. What is there already is not fetched, a part whose connection
// is lost is asked for again, and a page that is opened again goes on where the one before it was.
import type { Machine } from "../../web/src/machine.ts";

export interface Listed { path: string; size: number; digest?: string; executable?: boolean; link?: string }

/** The files one behind the other, cut every `part' bytes; each part is a file named by its digest, compressed or not. */
export interface Parts { files: Listed[]; parts: string[]; part: number; packed?: boolean }

/** What the files in the volume are, by their paths: written now and then, and after the last. */
const kRecord = "/.files";
const kSavedEach = 32 << 20;
/** Parts under way at a time, and how long nothing may come of one before it is asked for again. */
const kTogether = 4;
const kSilence = 15_000;

export const sizeOf = ({ files }: Parts) => files.reduce((sum, { size }) => sum + size, 0);
const markOf = ({ digest, executable, link }: Listed) => link !== undefined ? `-> ${link}` : `${digest}${executable ? " x" : ""}`;
/** No use in asking again. */
class Replaced extends Error {}
const pause = (ms: number) => new Promise((resolve) => setTimeout(resolve, ms));

async function digestOf(bytes: Uint8Array<ArrayBuffer>): Promise<string> {
  const digest = new Uint8Array(await crypto.subtle.digest("SHA-256", bytes));
  return Array.from(digest, (byte) => byte.toString(16).padStart(2, "0")).join("");
}

/** A part, however often its connection is lost; `lost' is told each time. */
async function partNamed(name: string, packed: boolean, lost: () => void): Promise<Uint8Array> {
  for (let wait = 500; ; wait = Math.min(2 * wait, 8000)) {
    const abort = new AbortController();
    let silence = setTimeout(() => abort.abort(), kSilence);
    const heard = () => {
      clearTimeout(silence);
      silence = setTimeout(() => abort.abort(), kSilence);
    };
    try {
      const response = await fetch(`files/${name}`, { signal: abort.signal });
      if (response.status === 404) throw new Replaced("this page was replaced by another one: open it again");
      const body = response.body!.pipeThrough(new TransformStream<Uint8Array<ArrayBuffer>, Uint8Array<ArrayBuffer>>({
        transform(some, to) {
          heard();
          to.enqueue(some);
        },
      }));
      const bytes = new Uint8Array(await new Response(packed ? body.pipeThrough(new DecompressionStream("gzip")) : body).arrayBuffer());
      if (await digestOf(bytes) === name) return bytes;
    } catch (error) {
      if (error instanceof Replaced) throw error;
    } finally {
      clearTimeout(silence);
    }
    lost();
    await pause(wait);
  }
}

/** Puts what the machine lacks where it belongs. `told' is given how many bytes are there of how many, and whether they come. */
export async function fill(machine: Machine, { files, parts, part, packed = false }: Parts,
                           told: (done: number, all: number, isLost: boolean) => void): Promise<void> {
  const there: Record<string, string> = await machine.readFile(kRecord)
    .then((bytes) => JSON.parse(new TextDecoder().decode(bytes)), () => ({}));
  let end = 0;
  const lacking = files.map((file) => ({ file, begin: end, end: end += file.size }))
    .filter(({ file }) => there[file.path] !== markOf(file));
  if (!lacking.length) return;
  const all = lacking.reduce((sum, { file }) => sum + file.size, 0);
  const wanted: number[] = [];
  for (const { begin, end } of lacking)
    for (let index = Math.floor(begin / part); index * part < end; ++index) if (wanted.at(-1) !== index) wanted.push(index);

  let done = 0, saved = 0;
  // Those behind the one that is written are fetched meanwhile, and one that was written is given up.
  const under = new Map<number, Promise<Uint8Array>>();
  const partAt = (index: number) => {
    for (const before of under.keys()) if (before < index) under.delete(before);
    while (under.size < kTogether && wanted.length) {
      const next = wanted.shift()!, coming = partNamed(parts[next], packed, () => told(done, all, true));
      coming.catch(() => {}); // it is thrown where the part is asked for
      under.set(next, coming);
    }
    return under.get(index)!;
  };
  const save = async () => {
    await machine.putFile(kRecord, JSON.stringify(there));
    await machine.save();
    saved = done;
  };
  for (const { file, begin, end } of lacking) {
    if (file.link !== undefined) await machine.putLink(file.path, file.link);
    else
      await machine.putFile(file.path, (async function* () {
        for (let at = begin; at < end; ) {
          const index = Math.floor(at / part), some = (await partAt(index)).subarray(at - index * part, end - index * part);
          yield some;
          at += some.length;
          done += some.length;
          told(done, all, false);
        }
      })(), { executable: file.executable });
    there[file.path] = markOf(file);
    if (done - saved >= kSavedEach) await save();
  }
  await save();
}
