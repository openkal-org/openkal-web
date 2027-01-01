# The page's TLS end

A page has no sockets, so it is its programs' network itself. Where a program connects to port 443 the page is the
server: it ends the TLS connection, reads the request and answers it by `fetch`. This is that server's side of TLS, as
one WebAssembly module, `tls.wasm`, which [`web/src/tls.ts`](../../web/src/tls.ts) runs.

It makes an authority as it starts: an ECDSA P-256 key, which stays in the module's memory, and a certificate that
programs are told to trust. For the name a client asks for (SNI), or else the address it connected to, it makes a
certificate signed by that authority, once; the 1024 used most recently are kept. All of them share one second key.

TLS 1.2 and 1.3, X25519 and P-256, ChaCha20-Poly1305 and AES-GCM, ALPN `http/1.1`. In TLS 1.2 ChaCha20-Poly1305 is
preferred; in TLS 1.3 Mbed TLS takes the client's first, which is AES-256-GCM for OpenSSL and Node.

## What it is not

It opens no connection and parses no HTTP. It is no client. It has no session tickets, resumption, early data, client
certificates, RSA or DTLS. It does not renegotiate, and a TLS 1.3 KeyUpdate ends the connection.

## Building and testing

[Mbed TLS](https://github.com/Mbed-TLS/mbedtls) 3.6.8 with a configuration that has this side alone
([patches](patches/mbedtls-3.6.8-config.patch)). The module imports `env.random`, `env.now` and
`env.emscripten_notify_memory_growth`, and no memory: its own is 1 MiB at the start and 256 MiB at most.

```
mcpp build --target wasm32-emscripten --profile release                       # in this directory
TLS=modules/tls/target/wasm32-emscripten/release/bin/tls.wasm node --test web/tests/tls.test.ts    # at the root
```

## What it costs

Node 26.7 on one core of an Intel i9-13900K. But for the first row of times, the time spent inside the module.

| | |
|---|---|
| size | 170 KB, 74 KB compressed (gzip -9) |
| in a fresh process: compiling and starting, then the first handshake | 15 ms, then 18 ms |
| start, with the authority | 0.9 ms |
| first connection to a host (its certificate and the handshake), warm | 1.7 ms |
| a further one, warm | 1.4 ms |
| ChaCha20-Poly1305, each way | 330 to 450 MiB/s |
| AES-GCM, each way | 105 to 115 MiB/s |
| memory for a connection | 35 KB |
