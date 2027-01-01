// Programs in an okb (openkal-image, docs/okb.md), as far as a page starts them: which image is entered, and a
// translation of it that the okb brings along. An okb is a ZIP archive; it is read where it lies, a part at a time.

/** A file, read where it is asked for. */
export interface Readable {
  size: number;
  read(at: number, size: number): Uint8Array<ArrayBuffer>;
}

interface Member {
  method: number;
  packed: number;
  size: number;
  at: number;
}

interface Manifest {
  okb: number;
  entry?: string;
  architectures: Record<string, { dir?: string; entry?: string }>;
  files?: Record<string, { sha256?: string; size?: number; of?: string; by?: string }>;
}

const kEnd = 0x06054b50, kEnd64 = 0x06064b50, kEntry = 0x02014b50;
const kNewest = 2;
const viewOf = (bytes: Uint8Array) => new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
const textOf = (bytes: Uint8Array) => new TextDecoder().decode(bytes);

/** The members, by the directory at the archive's end. */
function membersOf(file: Readable): Map<string, Member> {
  const tail = file.read(Math.max(0, file.size - 65536 - 22), Math.min(file.size, 65536 + 22));
  const view = viewOf(tail);
  let end = tail.length - 22;
  while (end >= 0 && view.getUint32(end, true) !== kEnd) --end;
  if (end < 0) throw new Error("the okb has no directory of its members");
  let count = view.getUint16(end + 10, true), size = view.getUint32(end + 12, true), at = view.getUint32(end + 16, true);
  if (at === 0xffffffff || size === 0xffffffff || count === 0xffff) {
    const locator = view.getBigUint64(end - 20 + 8, true);
    const far = viewOf(file.read(Number(locator), 56));
    if (far.getUint32(0, true) !== kEnd64) throw new Error("the okb's directory cannot be read");
    count = Number(far.getBigUint64(32, true));
    size = Number(far.getBigUint64(40, true));
    at = Number(far.getBigUint64(48, true));
  }
  const bytes = file.read(at, size), entries = viewOf(bytes);
  const members = new Map<string, Member>();
  for (let from = 0; count > 0; --count) {
    if (entries.getUint32(from, true) !== kEntry) throw new Error("the okb's directory cannot be read");
    const nameSize = entries.getUint16(from + 28, true), extraSize = entries.getUint16(from + 30, true);
    const member: Member = {
      method: entries.getUint16(from + 10, true), packed: entries.getUint32(from + 20, true),
      size: entries.getUint32(from + 24, true), at: entries.getUint32(from + 42, true),
    };
    // What does not fit in 32 bits is in a field of its own, in this order.
    const extraEnd = from + 46 + nameSize + extraSize;
    for (let field = from + 46 + nameSize; field + 4 <= extraEnd; field += 4 + entries.getUint16(field + 2, true)) {
      if (entries.getUint16(field, true) !== 1) continue;
      let next = field + 4;
      for (const what of ["size", "packed", "at"] as const) {
        if (member[what] !== 0xffffffff) continue;
        member[what] = Number(entries.getBigUint64(next, true));
        next += 8;
      }
    }
    members.set(textOf(bytes.subarray(from + 46, from + 46 + nameSize)), member);
    from = extraEnd + entries.getUint16(from + 32, true);
  }
  return members;
}

async function contentOf(file: Readable, { method, packed, size, at }: Member): Promise<Uint8Array<ArrayBuffer>> {
  const head = viewOf(file.read(at, 30));
  const bytes = file.read(at + 30 + head.getUint16(26, true) + head.getUint16(28, true), packed);
  if (method === 0) return bytes;
  if (method !== 8) throw new Error("a member of the okb is packed in a way that is not read");
  const plain = new Uint8Array(await new Response(
    new Blob([bytes]).stream().pipeThrough(new DecompressionStream("deflate-raw"))).arrayBuffer());
  if (plain.length !== size) throw new Error("a member of the okb is damaged");
  return plain;
}

export interface Entered {
  /** The image's member, and what it has to be; `content' reads it. */
  name: string;
  sha256: string;
  content(): Promise<Uint8Array<ArrayBuffer>>;
  /** The module okbc translated it to, where the okb has one and who made the okb is trusted. */
  translated(): Promise<Uint8Array<ArrayBuffer> | undefined>;
}

// `Uint8Array.toHex' is in Safari from 18.2 on.
const hexadecimal = (bytes: Uint8Array) => Array.from(bytes, (byte) => byte.toString(16).padStart(2, "0")).join("");

export const digestOf = async (bytes: Uint8Array<ArrayBuffer>) =>
  hexadecimal(new Uint8Array(await crypto.subtle.digest("SHA-256", bytes)));

/** The image that is entered as `started' is started; `trusted' are the keys of those whose translations are used. */
export async function entered(file: Readable, started: string, trusted: string[]): Promise<Entered> {
  const members = membersOf(file);
  const described = members.get("okb.json");
  if (!described) throw new Error("the archive has no okb.json");
  const said = await contentOf(file, described);
  const manifest: Manifest = JSON.parse(textOf(said));
  if (manifest.okb > kNewest) throw new Error(`the okb is of form ${manifest.okb}, which is newer than what is read here`);
  const machine = manifest.architectures?.aarch64;
  if (!machine) throw new Error(`the okb has images for ${Object.keys(manifest.architectures ?? {}).join(", ")} and none for aarch64`);
  const own = started.slice(started.lastIndexOf("/") + 1).replace(/\.okb$/, "");
  const directory = machine.dir ?? "aarch64";
  const byName = `${directory}/${own}.oke`;
  const name = members.has(byName) ? byName : `${directory}/${machine.entry ?? manifest.entry}`;
  const member = members.get(name), stated = manifest.files?.[name]?.sha256;
  if (!member || !stated) throw new Error(`the okb names ${name} and does not have it`);

  const isTrusted = async () => {
    const seal = members.get("okb.sig");
    if (!seal || !trusted.length) return false;
    const bytes = await contentOf(file, seal);
    if (bytes.length !== 96 || !trusted.includes(hexadecimal(bytes.subarray(0, 32)))) return false;
    const key = await crypto.subtle.importKey("raw", bytes.subarray(0, 32), "Ed25519", false, ["verify"]);
    return crypto.subtle.verify("Ed25519", key, bytes.subarray(32), said);
  };
  return {
    name,
    sha256: stated,
    async content() {
      const bytes = await contentOf(file, member);
      if (await digestOf(bytes) !== stated) throw new Error(`${name} is not what the okb says it is`);
      return bytes;
    },
    async translated() {
      const found = Object.entries(manifest.files ?? {}).find(([, { of, by }]) => of === name && by?.startsWith("okbc "));
      const brought = found && members.get(found[0]);
      if (!brought || !(await isTrusted())) return undefined;
      const bytes = await contentOf(file, brought);
      return await digestOf(bytes) === found[1].sha256 ? bytes : undefined;
    },
  };
}
