# The carrier

A page has no sockets. `openkal.conn` and `openkal.datagram` reach the programs of the same page by themselves;
what lies outside is reached through a **carrier**: a program at the other end of a WebSocket that opens
connections and sends datagrams for the page. This document states what the two say to each other.

## 1. Scope

- The addresses of the loopback (`127.0.0.0/8`, `::1`) are the page's own. A program that connects to one reaches
  a listener in the page or is refused; the carrier is never asked.
- Every other address is the carrier's. Without a carrier such a connection is refused as unreachable.
- Listening is for the page alone. A carrier opens no port on behalf of a page.
- The carrier sees what the page sends: addresses, ports, and bytes. Content that a program encrypts (TLS) stays
  encrypted to it.

## 2. The connection

- A WebSocket with the subprotocol `openkal-carrier`. Every message is binary and holds one frame.
- The page connects when it begins. The carrier's first frame is *hello*.
- When the WebSocket ends, every open way ends: a connection is broken, an endpoint receives nothing more.
  The page connects again, after 0.25 s at first and at most 4 s later each time; until *hello* a program that opens a
  way is refused. An app that was suspended has lost its sockets and listens again at the same port.
- Numbers are little-endian. A frame is one byte of kind, four bytes of the way's number, and the rest.
- The page chooses a way's number. A number is used again only after *close* was sent for it.

## 3. Addresses

An address in a frame is one byte with the count of its bytes (4 or 16), those bytes in network order, and two bytes
with the port.

## 4. Frames

| kind | name | from | the rest |
|---|---|---|---|
| 1 | open | page | one byte, 0 for a connection or 1 for a datagram endpoint; the address to connect to, or to bind |
| 1 | open | carrier | one byte, 0 or the error as openkal numbers it; the local address |
| 2 | bytes | both | bytes of the connection |
| 3 | finish | both | nothing: no more bytes follow in this direction |
| 4 | close | page | nothing: the way is over, and what is under way for it is dropped |
| 5 | room | both | four bytes: so many bytes more may be sent |
| 6 | letter | both | an address, whose datagram it is or who it is for; the datagram |
| 7 | hello | carrier | JSON: `{"nameservers": [address, ...]}` |

- *open* of a connection is answered once. *open* of a datagram endpoint is not answered.
- A carrier may bound how many ways there are at a time. Beyond that a connection is refused, and an endpoint
  neither sends nor receives.
- *bytes* and *finish* precede the answer to *open* from neither side.
- A connection that breaks after it was opened is *finish* from the carrier.
- A datagram the carrier cannot send is dropped.

## 5. Flow

Each side may send 1 MiB of *bytes* on a way before it hears of room. The receiver says *room* for what it handed on:
the page when a program has read it into its stream, the carrier when the system has accepted it. A side that sends
more than it has room for breaks the protocol, and the other may end the WebSocket.

## 6. Name servers

The page writes the addresses of *hello* to `/etc/resolv.conf`, where a program finds them. A name server of the
carrier's system that stands at that system's loopback would name the page's own there. The carrier therefore gives
an address outside the loopback in its place (192.0.2.0/24, RFC 5737, belongs to nobody) and takes letters to it, and
answers from it, for that name server.

## 7. Who may use it

A carrier acts with the rights of the system it runs on, so it serves only whom it was started for:

- it listens on the loopback, or behind a connection that is authenticated and encrypted;
- its address holds a secret of at least 128 bits, given to the page by whoever started both;
- it refuses a WebSocket whose `Origin` is not the page's. A request without one is not a page's: engines always say it;
- it refuses every address that is not the Internet's, unless whoever started it has said otherwise: its own system's, those of
  a local network, and those of IPv6 that have one of these in them. A page that is not what it seems would reach a router with
  them. The page names addresses and not names, so what a name leads to is known when this is asked. Name servers that the
  carrier itself named (6) are reached for letters to them.

`modules/carrier` is a carrier as a C++ library, for an app that has the page in a web view, and `apps/serve` a program
over it. It serves the page's files at the same port, isolated as shared memory needs, beneath a word in the address. The
port is part of the page's origin, by which an engine keeps what the page stores: an app uses the same one each time. A
page that comes by a scheme of the app's own is not isolated in WebKit, and has no shared memory among its workers.
