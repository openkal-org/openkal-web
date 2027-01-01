# The page as the network

A page has no sockets. What lies outside it is reached through a [carrier](carrier.md), or by the page itself, which reads what
other sites let it read. This document states what programs find in the second case, and how the two go together. Programs are
the same in both: they ask for a name, connect, and trust certificates.

## 1. What programs find

| A program | The page |
|---|---|
| asks for the address of a name | answers itself. Each name has an address of 198.18.0.0/15 (RFC 2544), which is nobody's, as long as there is the page. A name of one word is nobody's, and `localhost` is the machine's own |
| connects to port 80 | reads its requests and answers them with what `fetch` brings |
| connects to port 443 | the same behind TLS, which ends in the page |
| connects to another port | refuses at once: nobody listens |
| sends a datagram that is no question for a name | drops it |

A connection is open once the site gave a sign of itself, and not before: programs choose among sites by how soon they have
one, and give up what has none. The page asks each site for that by a `HEAD` of `/`, at most once a minute. A browser does not
tell it whether the sign was an answer or a failure; the connection is open then, and the request in it tells.

The host of a request is the one it names, or the name its address was given for; of TLS, the one the program asked for (SNI).

## 2. Whom programs trust

The page makes an authority as the machine begins. Its key is in the page's memory alone and is gone with it; what is
packed or carried away of a system does not trust anybody by it.

- `/run/openkal-web/certificates.pem` holds the system's certificates and this one. No file of a package is changed.
- A program that the page starts is told of it by `SSL_CERT_FILE`, `CURL_CA_BUNDLE`, `GIT_SSL_CAINFO`, `REQUESTS_CA_BUNDLE` and
  `CARGO_HTTP_CAINFO`, and by `NODE_EXTRA_CA_CERTS` of the page's alone; programs it starts have these from it. One that is set
  stays, but for the first, whose certificates are in the file then.
- They are set with a carrier as well: programs that began then are right also where the page is the network later. With a carrier
  a connection is encrypted up to the site, and its own certificate is checked by the program.
- Who the other side is, is checked by the browser, in `fetch`.

A program that brings a list of its own, or knows the certificate it expects, does not trust the page and says so.

## 3. What a page may read

`fetch` reads what a site lets pages read (CORS). Where it fails, the program is answered with the status 502 and a text that
names the address, what is known of the reason, and what a person can do (`MachineOptions.page.advice`).

- A page that came over https may read nothing over http. Such an address is read over https.
- What needs to be asked for in advance, as a request with `Authorization`, many sites do not answer.
- Of the headers of an answer a page sees those that every page may see, and those the site names.
- `MachineOptions.page.instead` has addresses read at another place: of files the page has itself, where their site lets
  nobody read them. Who wants to know whether they are the same checks what they hold, as package managers do.

## 4. Requests and answers

HTTP/1.1 and 1.0. One request of a connection is under way at a time, and those behind it wait, so that answers keep their order.

| | What the program finds |
|---|---|
| the length of an answer | not said, for the browser decoded the content: it comes in chunks, and in HTTP/1.0 up to the end of the connection. That of `HEAD` is said where it is known to be right |
| an answer that broke off | does not look whole: its last chunk is missing, and TLS is not ended |
| a redirection | was followed already; a `POST` became a `GET` where browsers have it so |
| a part (`Range`) | its `Content-Range`, made from what was asked and what came where the site does not let it be read; of the last so many bytes of a file there is none to make, and the answer is 502 |
| conditions and the caching of a `GET` | are left to the browser; of a request that writes they go along |
| cookies, `Origin`, `Referer` and others a page may not set | do not go along |
| a body of more than 512 MiB in a request | 413: the page has to hold it whole |
| WebSocket, `CONNECT`, `TRACE`, a `GET` with a body | 501, with the reason |

What a program does not take waits, 1 MiB at most, and then the browser does not read on.

## 5. With a carrier

- Where there is one, it has all connections, but those to an address the page gave a name.
- While it is away the page does what it can. The carrier is tried again, after 0.25 s at first and at most 4 s later each
  time, and has the next connections once it is there.
- `Machine.changeNetwork` has another one carry, or the page itself. The one before is left when the new one is there; the
  connections it carried end, and programs go on. Where nobody is there, all stays as it was.
