// The libraries that programs opened, as modules (images.ts opens them in a program's memory). One module is for every program:
// a library is known by the SHA-256 of its image, and a file by what tells it, as it is, from any other.

export interface Library {
  module: WebAssembly.Module;
  size: number;
  /** What tells the files that were found to hold the image. */
  keys: Set<string>;
  /** A file of the kernel with the module's bytes: its number. */
  open(): number;
}
/** By the digest of the image. */
export type Those = Map<string, Library>;
/** What a worker has: by the digest, what it knows the files by. */
export type Told = Map<string, Set<string>>;
export interface News {
  libraries?: { digest: string; module: WebAssembly.Module; keys: string[] }[];
  /** Those it is to have no longer. */
  gone?: string[];
}

export class Libraries {
  /** The one that was asked for last is at the end. */
  readonly #known: Those = new Map();
  readonly #openedBy = new WeakMap<WebAssembly.Module, Those>();
  readonly #isHeld: (digest: string) => boolean;
  readonly #most: number;
  /** Beyond `most' bytes, those that were asked for longest ago and that no program has are given up. */
  constructor(isHeld: (digest: string) => boolean, most = 64 << 20) {
    this.#isHeld = isHeld;
    this.#most = most;
  }

  get(digest: string): Library | undefined {
    return this.#known.get(digest);
  }
  /** What programs of a module opened: the next one has them without asking. */
  openedBy(module: WebAssembly.Module): Those {
    return new Map([...this.#openedBy.get(module) ?? []].filter(([digest]) => this.#known.has(digest)));
  }
  opened(by: WebAssembly.Module, digest: string, library: Library, key: string) {
    this.#known.delete(digest);
    this.#known.set(digest, library);
    if (key) library.keys.add(key);
    this.#openedBy.set(by, this.openedBy(by).set(digest, library));
    let all = [...this.#known.values()].reduce((sum, { size }) => sum + size, 0);
    for (const [each, { size }] of [...this.#known]) {
      if (all <= this.#most) return;
      if (each === digest || this.#isHeld(each)) continue;
      this.#known.delete(each);
      all -= size;
    }
  }

  /** What a worker has to be told that is to run a program with these; it is taken to know it then. */
  news(told: Told, those: Those): News {
    const news: News = {}, gone = [...told.keys()].filter((digest) => !this.#known.has(digest));
    const libraries = [...those].filter(([digest, { keys }]) => !told.has(digest) || [...keys].some((key) => !told.get(digest)!.has(key)))
      .map(([digest, { module, keys }]) => ({ digest, module, keys: [...keys] }));
    for (const digest of gone) told.delete(digest);
    for (const { digest, keys } of libraries) told.set(digest, new Set(keys));
    if (gone.length) news.gone = gone;
    if (libraries.length) news.libraries = libraries;
    return news;
  }
}
