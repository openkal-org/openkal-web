// The service worker of a page whose server does not isolate it (src/isolate.ts): every answer passes here, and is given
// the headers that do.
const worker = globalThis as any;

worker.addEventListener("install", () => worker.skipWaiting());
worker.addEventListener("activate", (event: any) => event.waitUntil(worker.clients.claim()));
worker.addEventListener("fetch", (event: any) => {
  const { request } = event as { request: Request };
  // What a page asks its cache alone for cannot be asked for here.
  if (request.cache === "only-if-cached" && request.mode !== "same-origin") return;
  event.respondWith(fetch(request).then((answer) => {
    // Nothing can be said of one that the page may not look into.
    if (answer.type === "opaque" || answer.type === "opaqueredirect" || answer.type === "error") return answer;
    const headers = new Headers(answer.headers), { status, statusText } = answer;
    headers.set("Cross-Origin-Opener-Policy", "same-origin");
    headers.set("Cross-Origin-Embedder-Policy", "require-corp");
    headers.set("Cross-Origin-Resource-Policy", "cross-origin");
    return new Response(answer.body, { status, statusText, headers });
  }));
});
export {};
