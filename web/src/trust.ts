// Whom programs trust where the page is their network (docs/spec/network.md): whom they trusted before, and the page. They go by
// files that variables of their environment name.

/** All whom programs trust, and the page; and the page alone, for those that are told only of who comes in addition. */
const kAll = "/run/openkal-web/certificates.pem", kPage = "/run/openkal-web/page.pem";
/** Where systems keep whom they trust, the first there is. */
const kOfSystem = ["/etc/ssl/certs/ca-certificates.crt", "/etc/ssl/cert.pem", "/etc/pki/tls/certs/ca-bundle.crt"];
/** What programs read: OpenSSL's and most others, curl's, git's, Python's requests, Rust's cargo. */
const kNames = ["SSL_CERT_FILE", "CURL_CA_BUNDLE", "GIT_SSL_CAINFO", "REQUESTS_CA_BUNDLE", "CARGO_HTTP_CAINFO"];

export interface Files {
  /** What a file holds, or nothing where there is none. */
  read(path: string): Promise<Uint8Array | undefined>;
  write(path: string, bytes: Uint8Array): void;
}

export class Trust {
  readonly #authority: string;
  readonly #files: Files;
  /** What the file holds beside the page's. */
  #others?: string;

  constructor(authority: string, files: Files) {
    this.#authority = authority;
    this.#files = files;
  }

  /** The environment of a program that is to begin. What it has of its own stays, and is among those in the file. */
  async given(variables: Record<string, string>): Promise<Record<string, string>> {
    const others = await this.#othersOf(variables.SSL_CERT_FILE);
    if (others !== this.#others) {
      const text = new TextEncoder();
      this.#files.write(kPage, text.encode(this.#authority));
      this.#files.write(kAll, text.encode(`${others}${others && !others.endsWith("\n") ? "\n" : ""}${this.#authority}`));
      this.#others = others;
    }
    const all = Object.fromEntries(kNames.map((name) => [name, kAll]));
    return { ...all, NODE_EXTRA_CA_CERTS: kPage, ...variables, SSL_CERT_FILE: kAll };
  }

  async #othersOf(own?: string): Promise<string> {
    for (const path of own && own !== kAll ? [own, ...kOfSystem] : kOfSystem) {
      const bytes = await this.#files.read(path);
      if (bytes) return new TextDecoder().decode(bytes);
    }
    return "";
  }
}
