// The modules that images were translated to, kept among the machine's files by what each image is, under the name okbc
// gives them (okbc, docs/spec/module.md, "Where a module is kept").
import { imageOf } from "./image.ts";
import type { Kernel } from "./kernel.ts";

/** Those of the first translation cannot be stopped as they compute (M-21); one that is started again is translated anew. */
const kLeast = 2;
/** Those that came with the system, for everybody; nothing is written there. */
const kInstalled = "/usr/lib/okbc/translated";
/** What the user's own may take together, in bytes. */
const kMost = 2 ** 30;
/** One that is used is marked so, at most this often. */
const kOften = 3_600_000;

interface Entry {
  path: string;
  name: string;
  size: number;
  /** In ms, as `Date.now' counts. */
  modified: number;
}

export class Translations {
  readonly #kernel: Kernel;
  #least = kLeast;
  constructor(kernel: Kernel) {
    this.#kernel = kernel;
  }

  /** The files of a directory whose names begin so, in the order names have. */
  * #files(directory: string, begin = ""): Generator<Entry> {
    const { exports } = this.#kernel, kFile = 1, kAbout = 24, kRoom = 256;
    const at = exports.page_take(kAbout + kRoom) >>> 0;
    try {
      for (let name = begin; ; ) {
        const size = this.#kernel.call("page_entry_after", directory, name, at + kAbout, kRoom, at) >>> 0;
        if (!size || size > kRoom) return;
        const all = this.#kernel.bytes(at, kAbout + size).slice(), about = new DataView(all.buffer);
        name = new TextDecoder().decode(all.subarray(kAbout));
        if (!name.startsWith(begin)) return;
        if (about.getFloat64(0, true) !== kFile) continue;
        yield { path: `${directory}/${name}`, name, size: about.getFloat64(8, true), modified: about.getFloat64(16, true) / 1e6 };
      }
    } finally {
      exports.page_give_back(at);
    }
  }

  /** The user's own, by the variables of a program. */
  ofUser(program: number): string {
    return this.#kernel.text((to, room) => this.#kernel.exports.page_translations(program, to, room));
  }

  /**
   * The module of an image by the image's digest, or undefined where there is none: the user's own before one that came with the
   * system, the newest first. One that `opened' cannot open is as if there were none.
   */
  async find(own: string, digest: string, opened: (path: string) => Promise<WebAssembly.Module>): Promise<WebAssembly.Module | undefined> {
    const begin = `${digest}-wasm32-`;
    for (const directory of [own, kInstalled]) {
      const all = [...this.#files(directory, begin)].map((file) => ({ file, number: Number(file.name.slice(begin.length)) }))
        .filter(({ number }) => number >= this.#least).sort((one, other) => other.number - one.number);
      for (const { file } of all) {
        try {
          const module = await opened(file.path);
          imageOf(module);
          if (directory === own && Date.now() - file.modified > kOften) this.#kernel.call("page_touch", file.path);
          return module;
        } catch {
          if (directory === own) this.#kernel.call("page_remove", file.path);
        }
      }
    }
    return undefined;
  }

  /** Keeps what okbc just wrote of an image, by the number the module says; those that were used least recently make room for it. Gives where it is. */
  keep(own: string, digest: string, written: string, module: WebAssembly.Module): string {
    const { translation = 1 } = imageOf(module), name = `${digest}-wasm32-${translation}`;
    // An okbc before the least makes no others: what it makes is taken, then.
    this.#least = Math.min(this.#least, translation);
    this.#kernel.call("page_rename", written, `${own}/${name}`);
    const all = [...this.#files(own)].filter((file) => /^[0-9a-f]{64}-wasm32-\d+$/.test(file.name));
    let size = all.reduce((sum, file) => sum + file.size, 0);
    for (const file of all.sort((one, other) => one.modified - other.modified)) {
      if (size <= kMost) break;
      if (file.name === name) continue;
      this.#kernel.call("page_remove", file.path);
      size -= file.size;
    }
    return `${own}/${name}`;
  }
}
