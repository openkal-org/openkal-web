// The program of again.c as okbc writes it: an aarch64 image that clang 22 made (-Os -ffreestanding -fPIC -shared -ffixed-x18,
// pages of 65536 bytes, with openkal's note), translated with --no-copies. Unlike guest.c's module it can be begun anew in the
// instance it ran in (okbc, docs/spec/module.md, `okbc.renew'). Here it is compressed with gzip.
const kModule =
  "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";

export async function againFile(): Promise<Uint8Array<ArrayBuffer>> {
  const packed = Uint8Array.from(atob(kModule), (letter) => letter.charCodeAt(0));
  return new Uint8Array(await new Response(new Blob([packed]).stream().pipeThrough(new DecompressionStream("gzip"))).arrayBuffer());
}
