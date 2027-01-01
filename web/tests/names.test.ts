// The names that the page gives its programs (names.ts), asked for as their C library asks.
import { test } from "node:test";
import assert from "node:assert/strict";
import { isOfPage, Names } from "../src/names.ts";

const kA = 1, kAaaa = 28, kMx = 15;

function question(name: string, type = kA, of = 1): Uint8Array {
  const labels = name.split(".").flatMap((label) => [label.length, ...new TextEncoder().encode(label)]);
  return new Uint8Array([7, 9, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, ...labels, 0, 0, type, 0, of]);
}
/** What an answer says: how it went, and the addresses in it. */
function said(answer: Uint8Array | undefined) {
  assert.ok(answer);
  assert.equal(answer[2] & 0x80, 0x80, "it is an answer");
  if (!answer[7]) return { how: answer[3] & 15, address: undefined };
  // It is the last there is: behind the two bytes of its length.
  const size = [4, 16].find((size) => answer.at(-size - 2) === 0 && answer.at(-size - 1) === size)!;
  return { how: answer[3] & 15, address: answer.slice(-size) };
}

test("a name has one address, and the address that name", () => {
  const names = new Names();
  const first = said(names.answer(question("index.example.org"))), other = said(names.answer(question("example.org")));
  assert.equal(first.how, 0);
  assert.ok(isOfPage(first.address!) && isOfPage(other.address!));
  assert.notDeepEqual(first.address, other.address);
  assert.deepEqual(said(names.answer(question("Index.Example.ORG"))).address, first.address, "however it is written");
  assert.equal(names.at(first.address!), "index.example.org");
  assert.equal(names.at(other.address!), "example.org");
  assert.equal(names.at(new Uint8Array([198, 18, 77, 1])), undefined);
  assert.equal(names.at(new Uint8Array([1, 1, 1, 1])), undefined);
});

test("the question comes back as it was asked", () => {
  const asked = question("example.org"), answer = new Names().answer(asked)!;
  assert.deepEqual(answer.subarray(0, 2), asked.subarray(0, 2));
  assert.deepEqual(answer.subarray(12, asked.length), asked.subarray(12));
  assert.equal(answer[5], 1);
  assert.deepEqual([...answer.subarray(asked.length, asked.length + 2)], [0xc0, 12]);
});

test("what there is not is told apart from what is not known", () => {
  const names = new Names();
  // The name is there, and has nothing of that kind: who asks for both kinds takes the one.
  for (const type of [kAaaa, kMx]) assert.deepEqual(said(names.answer(question("example.org", type))), { how: 0, address: undefined });
  assert.deepEqual(said(names.answer(question("printer"))), { how: 3, address: undefined });
  assert.deepEqual(said(names.answer(question("example.org", kA, 3))), { how: 4, address: undefined });
  assert.deepEqual([...said(names.answer(question("localhost"))).address!], [127, 0, 0, 1]);
  assert.deepEqual([...said(names.answer(question("localhost", kAaaa))).address!], [...new Uint8Array(16).with(15, 1)]);
});

test("what is no question is not answered, or refused", () => {
  const names = new Names(), asked = question("example.org");
  assert.equal(names.answer(asked.subarray(0, 11)), undefined);
  assert.equal(names.answer(asked.with(2, 0x81)), undefined, "an answer");
  for (let size = 12; size < asked.length; ++size) assert.equal(said(names.answer(asked.subarray(0, size))).address, undefined, `${size} bytes`);
  assert.equal(said(names.answer(question("a b.example"))).address, undefined);
  assert.equal(said(names.answer(asked.with(12, 0xc0))).address, undefined, "a name that lies elsewhere");
  assert.equal(said(names.answer(asked.with(2, 0x29))).how, 4, "something else than a question");
  // Any bytes at all.
  let seed = 1;
  for (let time = 0; time < 20000; ++time) {
    const bytes = Uint8Array.from({ length: time % 64 }, () => (seed = Math.imul(seed, 1103515245) + 12345 >>> 0) >>> 24);
    names.answer(bytes);
  }
});

test("there is an end to the names, and it is told", () => {
  const names = new Names(), most = 2 ** 17 - 256;
  for (let at = 0; at < most; ++at) names.answer(question(`${at}.example`));
  assert.equal(said(names.answer(question("one.more.example"))).how, 2);
  const last = said(names.answer(question(`${most - 1}.example`))).address!;
  assert.deepEqual([...last], [198, 19, 255, 255]);
  assert.equal(names.at(last), `${most - 1}.example`);
});
