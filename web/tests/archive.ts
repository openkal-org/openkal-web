// An okb for the cases: a ZIP archive with the members it is given, packed or as they are.
const number = (value: number, size: number) =>
  Array.from({ length: size }, (_, at) => Math.floor(value / 256 ** at) % 256);

export async function archive(members: Record<string, Uint8Array<ArrayBuffer>>, packed = false): Promise<Uint8Array<ArrayBuffer>> {
  const parts: Uint8Array<ArrayBuffer>[] = [], entries: number[] = [];
  let at = 0;
  for (const [name, bytes] of Object.entries(members)) {
    const isPacked = packed && name !== "okb.json";
    const content = isPacked ? new Uint8Array(await new Response(
      new Blob([bytes]).stream().pipeThrough(new CompressionStream("deflate-raw"))).arrayBuffer()) : bytes;
    const called = [...new TextEncoder().encode(name)];
    // The sums are not read: what the manifest says is.
    const shared = [...number(20, 2), ...number(0, 2), ...number(isPacked ? 8 : 0, 2), ...number(0, 8),
      ...number(content.length, 4), ...number(bytes.length, 4), ...number(called.length, 2)];
    parts.push(new Uint8Array([...number(0x04034b50, 4), ...shared, 0, 0, ...called]), content);
    entries.push(...number(0x02014b50, 4), ...number(20, 2), ...shared, ...number(0, 12), ...number(at, 4), ...called);
    at += 30 + called.length + content.length;
  }
  const count = Object.keys(members).length;
  parts.push(new Uint8Array([...entries, ...number(0x06054b50, 4), ...number(0, 4), ...number(count, 2), ...number(count, 2),
    ...number(entries.length, 4), ...number(at, 4), 0, 0]));
  return new Uint8Array(await new Blob(parts).arrayBuffer());
}
