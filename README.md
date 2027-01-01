# openkal-web

[openkal](https://github.com/openkal-org/openkal) for a web page: programs that
[okbc](https://github.com/openkal-org/okbc) translated to WebAssembly run in the page's workers, over files,
terminals, tasks, processes and connections. Nothing runs on a server.

```ts
const machine = new Machine({ kernel, volume: "home", translator: "/bin/okbc", network: "wss://…" });
const terminal = await machine.terminal(80, 24, (bytes) => screen.write(bytes));
const program = await machine.run({ module: "/bin/luban", arguments: ["luban"], terminal });
await program.ended;
```

- **One kernel for all programs**: [okal](https://github.com/openkal-org/okal), 240 KB in memory all workers share. A call of a program is a call from
  one WebAssembly module to another, and takes 13 ns.
- **No special engine.** Shared memory and workers are enough: no stack switching, nothing of one browser alone.
- **Images are started as they are.** okbc, a program of the page like any other, translates an aarch64 image or an okb as
  it is first started; the module is kept by the image's digest. So are libraries that a program opens (`dlopen`), and
  the code that it writes as it runs, where it goes to it.
- **Files outlast the page**, in one file that is whole wherever its writing is cut off. They can be given a name as they
  are, and be gone back to: `takeSnapshot("before")`, and later `new Machine({ …, from: "before" })`.
- **The network by the page, or by a carrier.** Programs reach each other by themselves. What is outside the page reads for
  them where sites let it (HTTP and HTTPS, `page: {…}`); a carrier at the other end of a WebSocket carries everything else.

It is being built. Nothing is released, and what is described here changes without notice.

## What a page needs

It is isolated (`Cross-Origin-Opener-Policy: same-origin`, `Cross-Origin-Embedder-Policy: require-corp`), because its
workers share memory; one that is not is refused. Where the server only gives files, a service worker isolates the page,
which is loaded again once (`web/src/isolate.ts`). One that wants its files kept when storage is short asks for that
itself (`navigator.storage.persist()`). Safari is supported from 17.4 on; Firefox and Chromium as they are now.

## Building and testing

```
mcpp build --target wasm32-emscripten --profile release                       # kernel.wasm
cd apps/serve && mcpp build --profile release                                 # the server and carrier
cd modules/carrier && mcpp test                                               # the carrier
tools/check.sh types node                                                     # the whole, with Node
```

## Documents and examples

- [Design](docs/design.md) ([中文](docs/design.zh.md))
- [The page as its programs' network](docs/spec/network.md), and [what a carrier says](docs/spec/carrier.md)
- [What an app says that has the page](docs/spec/host.md)
- Examples: [a page with a terminal](examples/terminal), [a page as an app](examples/app)
