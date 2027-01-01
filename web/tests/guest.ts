// The program of guest.c as a module okbc could have written: with the section that says where it lies.
export function guestFile(bytes: Uint8Array): Promise<Uint8Array<ArrayBuffer>> {
  const entryOf = async () => {
    const memory = new WebAssembly.Memory({ initial: 32, maximum: 32, shared: true });
    const module = await WebAssembly.compile(bytes as BufferSource);
    const kal: Record<string, () => bigint> = {};
    for (const { module: from, name } of WebAssembly.Module.imports(module))
      if (from === "kal") kal[name] = () => 0n;
    const { exports } = await WebAssembly.instantiate(module, { okbc: { memory, main: new WebAssembly.Global({ value: "i32", mutable: true }), deeper: () => {} }, kal });
    return Number((exports.entry as () => bigint)());
  };
  return entryOf().then((entry) => {
    const said = new TextEncoder().encode(
      JSON.stringify({ format: 1, translation: 2, base: 65536, end: 1 << 20, entry, stop: 124, asked: 120, imports: [], weak: [] }));
    const name = new TextEncoder().encode("okbc");
    const size = said.length + name.length + 1;
    const section = new Uint8Array([0, (size & 0x7f) | 0x80, size >> 7, name.length, ...name, ...said]);
    const whole = new Uint8Array(bytes.length + section.length);
    whole.set(bytes);
    whole.set(section, bytes.length);
    return whole;
  });
}
