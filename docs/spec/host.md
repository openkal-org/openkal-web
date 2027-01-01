# Who has the page

An app that has the page in a web view shows its programs and keeps its secrets by itself. The page connects to it, and
the two say to each other what this document states. The app is called the **host** here.

## 1. Scope

- The host starts programs of the machine, each in a terminal of its own, and has what they write and how they end.
- The page asks the host for secrets, which programs keep by `openkal.secret`.
- The network is not part of it: that is [the carrier's](carrier.md), at another path of the same server. What is said
  there of who may use it (7) holds here.

## 2. The connection

- A WebSocket with the subprotocol `openkal-host`. Every message is binary and holds one frame, as the carrier's do: one
  byte of kind, four bytes of a number, and the rest. Numbers are little-endian. A **text** is four bytes with its length
  and its bytes, UTF-8 where it is shown to people.
- The page connects as it begins, and again as it does to the carrier. Its first frame is *hello*. The host has one page:
  a second connection takes the place of the first.
- A terminal has a number the host chose. It is used again only after *over*.

## 3. Frames

| kind | name | from | number | the rest |
|---|---|---|---|---|
| 1 | start | host | terminal | the program's path and its directory, texts; how many arguments, four bytes, and each, a text; the same of variables, as `NAME=value`; columns and rows, two bytes each |
| 2 | bytes | both | terminal | what was typed, or what is shown |
| 3 | size | host | terminal | columns and rows, two bytes each |
| 4 | end | host | terminal | nothing: the program is ended from outside |
| 4 | over | page | terminal | one byte, 0 where the program ended by itself, 1 where something ended it, 2 where it was not begun; four bytes, its status; a text, what went wrong |
| 5 | taken | host | terminal | eight bytes: how many bytes of the terminal the host took since it was begun |
| 6 | secret | page | question | one byte, 0 to get, 1 to put, 2 to remove; service and account, texts; the secret |
| 6 | secret | host | question | one byte, 0 or the error as openkal numbers it; the secret |
| 7 | hello | page | 0 | the terminals there are, four bytes each |
| 8 | noted | page | 0 | a text for whoever looks after the page: why a program was not begun, or that one is being translated |

## 4. Flow, and a connection that breaks

- The page keeps what a terminal showed until the host says that it took it. A program that writes more than the kernel
  holds of it waits.
- After *hello* the host says of each terminal it has how much it *took*, and the page sends what is behind that, and
  *over* where the program ended meanwhile. Until then it sends nothing of that terminal. So what a program writes while
  an app is suspended is shown once, and in full.
- The host ends a terminal the page has and it does not know. One it has and the page does not is over: the page began
  anew, and its programs with it.
- What is typed while there is no page waits for it. What was under way as the connection broke may be lost.
- A question for a secret that was under way is asked again by whoever asked; until then it is as if nobody had answered.
