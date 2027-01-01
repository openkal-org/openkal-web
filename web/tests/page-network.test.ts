// When the page says that a connection is open (page-network.ts). What goes through it is in http.test.ts and cases.ts.
import { test, type TestContext } from "node:test";
import assert from "node:assert/strict";
import { kStream, type Ways } from "../src/carrier.ts";
import { kServer } from "../src/names.ts";
import { PageNetwork, type PageNetworkOptions } from "../src/page-network.ts";

const turns = async () => { for (let time = 0; time < 8; ++time) await null; };

/** A network whose sites answer when the test says so. */
function begun(context: TestContext, options: PageNetworkOptions = {}) {
  const asked: { url: string; answer: PromiseWithResolvers<Response> }[] = [], said: string[] = [];
  context.mock.method(globalThis, "fetch", (url: string) => {
    const answer = Promise.withResolvers<Response>();
    asked.push({ url, answer });
    return answer.promise;
  });
  let letter: Uint8Array | undefined;
  const ways: Ways = {
    opened: (number, error) => void said.push(`${number} opened ${error}`), came: () => {}, room: () => {},
    finished: (number) => void said.push(`${number} finished`), letter: (_, bytes) => void (letter = bytes.slice()),
  };
  const network = new PageNetwork(options, ways);
  /** The address the page gives a name. */
  const addressOf = async (name: string) => {
    const labels = name.split(".").flatMap((label) => [label.length, ...new TextEncoder().encode(label)]);
    network.letter(1, new Uint8Array([0, 1, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, ...labels, 0, 0, 1, 0, 1]),
      { bytes: Uint8Array.from(kServer.split("."), Number), port: 53 });
    await turns();
    return letter!.slice(-4);
  };
  const open = async (number: number, name: string, port = 80) => {
    network.open(number, kStream, { bytes: await addressOf(name), port });
    await turns();
  };
  return { asked, said, network, open };
}

test("a connection is open once the site gave a sign", async (context) => {
  const { asked, said, open } = begun(context);
  await open(1, "slow.example");
  await open(2, "fast.example");
  assert.deepEqual(asked.map(({ url }) => url), ["http://slow.example/", "http://fast.example/"]);
  assert.deepEqual(said, []);
  asked[1].answer.resolve(new Response());
  await turns();
  assert.deepEqual(said, ["2 opened 0"]);
  // That it failed is a sign as well: an isolated page is told no more of an answer it may not read.
  asked[0].answer.reject(new TypeError("no"));
  await turns();
  assert.deepEqual(said, ["2 opened 0", "1 opened 0"]);
});

test("a site is asked for it once a minute", async (context) => {
  context.mock.timers.enable({ apis: ["Date"] });
  const { asked, said, open } = begun(context);
  await open(1, "a.example");
  await open(2, "a.example");
  asked[0].answer.resolve(new Response());
  await turns();
  await open(3, "a.example");
  assert.deepEqual(said, ["1 opened 0", "2 opened 0", "3 opened 0"]);
  assert.equal(asked.length, 1);
  context.mock.timers.tick(60_000);
  await open(4, "a.example");
  assert.equal(asked.length, 2);
});

test("one that was given up is not opened later", async (context) => {
  const { asked, said, network, open } = begun(context);
  await open(1, "a.example");
  network.close(1);
  asked[0].answer.resolve(new Response());
  await turns();
  assert.deepEqual(said, []);
});

test("what the page has itself is there", async (context) => {
  const { asked, said, open } = begun(context, { instead: { "http://a.example/files/": "/own/", "http://b.example/one": "/one" } });
  await open(1, "a.example");
  await open(2, "b.example");
  assert.deepEqual(said, ["1 opened 0", "2 opened 0"]);
  assert.equal(asked.length, 0);
});

test("other ports are nobody's, and so is that of TLS where the page has none", async (context) => {
  const { asked, said, open } = begun(context);
  for (const [number, port] of [[1, 22], [2, 443], [3, 0]]) await open(number, "a.example", port);
  assert.deepEqual(said, ["1 opened 9", "2 opened 9", "3 opened 9"]);
  assert.equal(asked.length, 0);
});

test("a page that came over https reads over https", async (context) => {
  Object.defineProperty(globalThis, "origin", { value: "https://page.example", configurable: true });
  context.after(() => void Reflect.deleteProperty(globalThis, "origin"));
  const { asked, open } = begun(context);
  await open(1, "a.example");
  assert.deepEqual(asked.map(({ url }) => url), ["https://a.example/"]);
});
