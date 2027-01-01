# Design

## 1. What it is

A program of openkal calls the functions of openkal, `kal_*`, and nothing else of the system it runs on. okbc
translates such a program's image to a WebAssembly module that imports the functions it calls. openkal-web provides
them in a page.

The whole consists of three parts:

| part | what | where |
|---|---|---|
| kernel | the functions, and all that programs share | [okal](https://github.com/openkal-org/okal), a kernel in C++ that is the same in a page as in a machine of its own. In `src/` is what it asks of a page, and what the page asks of it, as one module |
| runner | workers, memories, the keyboard and the screen, storage and network of the browser | TypeScript, `web/src`: what a page uses, and in `workers/` what runs in its workers |
| carrier | the page's files, and sockets for a page that is given one ([what it says](spec/carrier.md)) | a C++ library for an app or a server, `modules/carrier`; a program over it, `apps/serve` |

## 2. One kernel in shared memory

Every worker has an instance of the kernel over one shared memory. The kernel's state is there once: files, streams,
processes, tasks, handles. A program has a memory of its own, which its tasks share.

```
 page ── keeper ──┬── task worker: program's instance ─ kernel's instance ─┐
                  ├── task worker: program's instance ─ kernel's instance ─┼── the kernel's memory
                  └── store worker:                     kernel's instance ─┘
```

- **A call stays in its worker.** The program's module calls the kernel's export directly. No message is sent and no
  worker is woken, so a call that has nothing to wait for takes 13 ns, and opening and closing a file 0.8 µs.
- **Waiting is a futex.** A task waits at a word of its own. Whoever provides what it waits for wakes it. That needs no
  suspension of WebAssembly stacks, which not every engine has.
- **One lock.** All shared state is behind one lock, held for the time of a call and never while waiting. Its word names
  who holds it. A worker can be terminated at any moment, by the page or by the engine; one that was retired before is
  known not to change anything any more, and the lock is taken from it.
- **Bytes of a program pass one place.** The kernel never sees a program's memory: it asks its host to copy, and the
  host checks the range. A wrong pointer is an error of the call.
- **A kernel that fails says so.** Where a worker's engine stops it in the midst of a change, nobody can go on. The machine
  ends then, every program with it, and whoever waits for one learns why.

The alternative, a kernel in one worker that others send messages to, costs the waking of two workers for
every call, and is a queue in front of everything.

## 3. Programs and tasks

- A task is a worker. Workers of ended tasks are kept for the next, up to four; starting a task takes 1 to 3 ms.
- A program's memory holds its image where okbc placed it. The first instance fills it, and each task's instance finds it
  there.
- A program that starts another is told at once whether its file can be started; the page then compiles or finds the
  module and begins it. Compiled modules are kept by the file they came from, as it was and by whatever name, those used last up to
  192 MiB of them: an engine holds two and a half bytes for each byte of a module.
- What can be started is a module of okbc, an aarch64 image, an okb, which is entered by the image it is started as, and a
  script. An image needs a module that okbc made of it: one that a signed okb brings, where the page trusts who signed it;
  the user's own, in `$OKBC_CACHE` or `<user cache>/okbc/translated`; or one that came with the system, in
  `/usr/lib/okbc/translated`. It is found by the name okbc gives it (`okbc --key`), the highest number of a translation
  first, and one that cannot be compiled is as none. Where there is none and the page has okbc among its files, okbc is
  run to make one, and the start waits for it. Of an image with places that okbc cannot translate the rest is, and the
  program ends where it comes to such a place. The user's own take 1 GiB at most: those used least recently make room.
- Packages of openkal name their programs by a runner and a
  [launch record](https://github.com/openkal-org/openkal-image/blob/main/docs/names.md) beside the name. No runner is needed
  here, and one is a program of another system: a name whose file is one is started as its record says, with the arguments
  and variables it states.
- A program that ended leaves its other tasks to leave by their next call or at the next turn of a loop: the keeper writes
  the word of its memory at which a module of okbc looks there. They are gone within a few ms, and the memory is the next
  program's. To end the worker alone does not stop it everywhere: a worker of WebKit's computes on in WebAssembly for as
  long as the process of the page lives, with its memory and a processor, and after the page is loaded again; Chromium
  stops it after two seconds. So a page that is left waits until its programs were stopped, for 100 ms at most. A module
  that does not look is ended with its worker after 300 ms (6).
- A program that keeps requests to end for itself is told of one in openkal's way, by a word it waits at. One that
  computes calls nothing and would not look: the keeper writes another word as well, at which a module of okbc made from a
  program of Linux looks in its loops, and the C library runs the program's handler there (okbc, docs/spec/module.md,
  M-29). So an interruption typed at the terminal ends a loop of Python. Each worker knows whether the task it has is its
  program's main thread, which alone runs handlers.
- **A call that has no more stack is carried on by another worker.** An engine gives a worker's thread a stack of its own
  size, and WebKit's on Apple's systems is 512 KB: 474 calls of a function with 24 values, where a page has 26,360. A
  module of okbc counts what it uses of the room it is given. Where a call has none left, another worker of the same task
  makes it, over the same memory, while this one waits; a result, an exception and the program's end come back the same
  way. The room is measured in each worker as it begins (1 ms). Handing a call on takes 1 µs: both sides look at the
  word for a while before they sleep.
- **Memories by what the engine has.** A shared memory reserves addresses for the largest size it may grow to. Engines of
  desktops give 4 GiB to each, to few at a time, and have the range back late; a program that is to be started waits for
  one. WebKit on iOS keeps all memories of a page in one range: of 16 GiB in its sources since April 2024, of 2 GiB before
  (measured with an older iOS: 14 of 128 MiB, 3 of 512 MiB, none of 2 GiB). How much is free is asked with
  buffers that may grow and hold nothing: they take addresses from the same range, and the engine has them back as soon as
  they are let go (60 of 1 GiB in 0.3 ms), where a memory's are its own until garbage is collected. WebKit gives three
  memories 4 GiB each, whatever they may grow to, and the others share what is left, which is taken into account. It collects
  the garbage of a thread where it refuses that thread a memory, and not where it refuses a buffer. So where little is free
  the keeper asks for a memory that it will be refused, and has the page do the same: in a simulated iPad nothing was free any
  more once the page had put 24 MB of files and another machine had begun, for as long as the page itself collected nothing. The bytes
  of every `ArrayBuffer` lie in that range as well, and WebKit ends the page's process where it finds no room for what the
  network brings (seen in a simulated iPad, in two of eight runs while the range was filled to measure it): an eighth, 256
  MiB at most, is held for the engine whenever a memory is made. Where there is less than 64 GiB the kernel has an
  eighth, 512 MiB at most. Of the rest a program has a twelfth, or 256 MiB where that is less, or a thirty-second where that is more, and half of what
  is left at most; one with a large image has a quarter, or 1 GiB, or a sixth, or as much of it as there is; one that begins
  as a copy has the least there may be, for it begins another in a moment. What an ended
  program had comes back to the engine when that collects garbage, which may be too late: its memory is cleared and kept for
  the next one. With 1.5 GiB for all, of which nothing ever came back, a shell compiled, linked, translated and ran three
  programs one after another. Where they share,
  `kal_memory_info` says what all programs may have together and what of it none has, by which a program that begins others
  sees how many at a time; elsewhere it says the same of the program's own memory.
- **The least depends on the C library.** The allocator of openkal-musl before 0.33 takes its first range at a multiple of
  256 MiB, so a program needs 384 MiB, and 2 GiB are four programs. An allocator that aligns its ranges to 64 KiB, and asks
  for 64 MiB at first instead of 1 GiB (`MIMALLOC_ARENA_RESERVE`), needs 96 (`MachineOptions.least`). With both, in a
  machine held to 1.5 GiB for all, clang compiles a program that imports `std`, lld links it, okbc translates it and it
  runs: clang's memory ends at 264 MiB, where it was 1,160. Without them a shell could not start a second program there.
- **The kernel's memory has its size from the beginning.** It takes nothing of the device until it is written to. WebKit
  counts it all the same, as it does what each program's memory has grown to: together they may be three times what the
  device lets a page have (`BufferMemoryManager::memoryLimit`; 2.5 GiB in a simulator). Where there is little the kernel
  has 512 MiB at most. Before a
  change of 2026-11-19 WebKit reaches the instances of a memory, as it grows, by an object of the worker they are in, which
  is gone a moment before they are where that worker is ended; the page's process then fails. And a worker that stays in
  the kernel, as the volume's does, finds what was added out of its bounds: seen once in a simulated iPad. Of 24 pages that held 300 MB
  of files in memory and ran a compiler twice, 3 failed so. For the same reason a worker has a program's memory in one
  object, however many tasks it runs over it, for as long as the memory is used.
- **Of a memory what was written is known.** The kernel records which parts of a program's memory can be written, and which
  were given back and may still hold something. Only the first are copied. A program can also write where it was given
  nothing, which no engine reports: the memory of one that ended is cleared but for parts of 8 MiB and more in which it was
  given nothing, and these are cleared as the next program is given them. For the same reason a region is backed part by part: the kernel does not state that a reserved range may be used at once
  (`KAL_REGION_PROP_OVERCOMMIT`). Workers that have seen a memory that is not used again are ended, since a worker that
  waits collects nothing.
- **A program can begin in a copy of another's memory** (`kal_space_start`), and both hold the same handles. A file that is
  mapped to be written together is not copied, and the start refused then. A library makes `fork` of it by a jump in the
  copy, to a place no worker's stack has: that is okbc's part. A subshell of busybox takes 6 ms in Node.
- What programs write goes through one queue in the kernel, so that a screen shows it in the order it was written in,
  whichever worker wrote it.

### Libraries that a program opens

A program opens a library as it runs by openkal's loader (`oki_open` and the names beside it,
[openkal-image](https://github.com/openkal-org/openkal-image/blob/main/docs/images.md)); `dlopen` is made of it. Here the
page's side is that loader. A library is a module of its own, which okbc made of its image by itself, for every program
alike (okbc, [docs/spec/module.md](https://github.com/openkal-org/okbc/blob/main/docs/spec/module.md), M-22 to M-28).

- **What the loader knows lies in the program's memory**: which images there are, who holds them, which addresses are
  theirs. Every task finds it there, and so does a copy of the program, without the workers telling each other.
- **A task has an instance of a library from its first call of it on.** A call to an address of another image goes by a
  table of the images to the instance this task has; where there is none, it is made then.
- **The module is found as a program's is**: one that a signed okb brings, the user's own, one that came with the system,
  or one that okbc makes now, while the task waits. Modules are kept by the image's digest, up to 64 MiB of them and those
  that programs have; what programs of a module opened before, the next one has without asking.
- A program whose image needs libraries that it was not translated with has them opened before it begins, and is refused
  with the reason where one is not found.
- Images end as in the other runners: held by who opened them, by those that need them and by the tasks that were started
  in them, the last that began first. One that closes itself is returned to.
- A name that the loader of a later version has is never provided by `lenient`.

Where an initialiser of a library begins a copy of the program, the copy ends as the initialiser returns: what waits for
it is the page's side, which is not copied.

### Code that a program writes

A program may write code as it runs, into memory of `openkal.exec`, publish it and go there: the entry of a callback
(libffi), or what a pattern compiles to (PCRE2). A page cannot run such code. It has okbc translate it where the program
goes to it, and runs that (okbc, docs/spec/module.md, M-30 to M-33).

- **okbc is the one that the page has for images**, a program among its files. It is given the bytes of that memory and
  the address, and no program pays for this that writes no code.
- **The memory is the program's own**, in parts that hold nothing else, under a number as a library has one. What is
  known of it lies before it, for every task and for a copy of the program.
- **One translation is for all**: the page's worker keeps the modules by where the code lies and is entered and by its
  bytes, for every task and every program that writes the same. A task has an instance from its first call there on, and
  one that comes to another place of the same memory asks for what is entered there.
- **A translation holds for the bytes it was made of.** A program writes new code where old code was. It says so, as a
  processor asks for it, and each module counts that; the next call compares the bytes, and what is the same still is
  not made again.

`openkal.exec` keeps writing and running apart: memory is written, then published, then run. Here the memory can be
written afterwards too, for it is never run.

## 4. Files

Directories and names are in memory. The bytes of a file are in parts of 64 KiB, which are in memory, in the store, or
in both.

The store is [one file](https://github.com/openkal-org/okal/blob/main/docs/spec/volume.md) that one worker reads and
writes, because the engines give a file to one worker alone. It is the simplest form that has the property the whole
depends on: it is always the volume of one moment.

- **Changes go to new places.** Parts are written where nothing is, then a batch that names them, with a flush between.
  A cut leaves the batch valid or not, and the volume new or old.
- **What is written is a snapshot** without stopping the programs. A part that is changed while it is written is copied
  first. The lock is held only to list what changed.
- **What the store has may leave memory**, the longest unused first. Files may be larger than memory, and a volume is
  opened without reading them. The page gives a large file piece by piece, and the engine gets a module so. A file that
  is not all there yet has no name, and is no part of the volume when it is opened again.
- **A miss does not stop others.** A task that needs a part lets the lock go and waits for it.
- **The files can be gone back to as they were.** `takeSnapshot` gives a name to what there is, while programs run, and a
  machine that is begun `from` it has that. It takes room only for what is changed later. With 5,000 files of 200 MB in
  Node it takes 8 to 11 ms, and no more room; opening the volume takes as long with ten of them as with none.

One file of the page's storage for each file of a program would leave the order of their changes to the engine, and
opening a handle takes 0.1 ms (WebKit) to 14 ms (Firefox).

## 5. Connections and secrets

Connections between programs, and those to the page's own loopback, are kernel objects and never leave it. An address
outside goes to the carrier as a *way*. The kernel keeps a way's bytes in a ring and tells the keeper when there is
something to carry. The keeper has the WebSocket.

- **The page may be the network itself.** A page has no sockets, but it may read what other sites let it read, and
  package managers, `git` and `curl` want little more. So whoever asks for a name is given an address by the page, the
  connection to it ends there, and the requests in it are made by `fetch` ([what programs find](spec/network.md)).
  Programs are as they are: they speak TLS to an authority that the page made for itself, and the browser checks who the
  other side is. That costs an end of TLS in the page, 73 KB, and a gibibyte comes through it in about 10 s (Node, one core of a desktop).
- **What a site does not let a page read, a carrier brings.** It may come or go as programs run, and has the
  connections from then on.

Secrets are asked of whoever embeds the page (`secrets`: `get`, `put`, `remove`), a task at a time that waits for its
answer, up to 10 s. An app hands the system's keychain on. The kernel keeps no secret and overwrites what passed through
it. A page by itself has no store that others cannot read; without one `kal_secret_open` says that there is none.

- **An app may have the machine to itself.** Where a page is there for an app only, the app shows terminals and keeps
  secrets by itself: it starts programs, types, and has what they write, over a second WebSocket of the same server
  ([what they say](spec/host.md)). The page keeps what the app has not taken, so a program goes on over a connection that
  broke, and each byte is shown once. `apps/serve` runs a program of the page in a terminal of the system this way.

## 6. What is not provided

| | why |
|---|---|
| `openkal.debug` | a page cannot read the code that runs in it |
| of `openkal.exec`, memory at an address that the program names, and a file's bytes as code | code is translated where the program goes to it, from memory that the page gives; without okbc there is none of it |
| listening outside the page | a carrier opens no port |
| without a carrier, connections to other ports than 80 and 443, and what a site does not let a page read | a page has `fetch`, and no sockets |
| flushes that outlast the loss of power | a page cannot know it |
| two programs that write one mapped file | memories cannot be mapped into each other; the second is refused |
| an end, in WebKit, of a module of okbc's first translation that computes and calls nothing | it does not look for the word that stops it: the program is over for all others, and its worker computes on with its memory. Such modules are made anew where okbc is there |

A program that links something that is not provided is refused before it begins. With `lenient` it is begun, and the
function answers that it is not supported, but for the loader's names (`oki_…`), which have no such answer.

## 7. How it is held to openkal

- The kernel has tests of its own, in okal, where openkal's conformance suite runs on it within one program of Linux.
- The suite, built as an image, translated by okbc and run in a page, is the same suite over the whole.
- The store is written to a medium that records every write. The volume is read again from the state after each of them,
  with what was not flushed present, absent, present in part, and torn; and work goes on over a volume that is cut off
  again and again.
- The runner's cases run with Node and in WebKit, Firefox and Chromium. What openkal-image asks of a loader
  (`examples/images/run.sh`) is among them, with its images as okbc translates them.
- A program calls every function with whatever arguments, some thousand times from each of many beginnings. It may harm
  itself; a program beside it and one after it run as ever.

## 8. Measured

An x86-64 desktop, 2026-12-31 and 2027-01-01, release builds.

| | Node 26 | WebKit 27.2 |
|---|---|---|
| a call that returns at once | 13 ns | |
| open and close a file | 0.78 µs | |
| start a program and wait for its end | 4.4 ms | 6.5–7 ms |
| 96 MiB written and read again, with 16 MiB of memory for files | 283 ms | 210 ms |
| 8 MiB to a server on this machine and back | 100 ms | 82 ms |
| xlings, 12 MB of machine code: `xlings --version` | 257 ms | 217 ms |
| open a library that the worker has compiled before | 0.2–0.6 ms | |
| Python 3.15 that imports ten extension modules, each a library: first, and later | 190 ms; 67–90 ms | |
| an image of 1 MB of code: first start, translated in the page | | 1.98 s |
| the same after the browser was started again; and once more | | 25 ms; 5 ms |

Conformance: the suite of openkal 0.27.8 as an image, translated, with every operation that is provided here selected, on
a kept volume in Node 26: 571 held, 0 did not hold, 8 not observed (interfaces that are not provided, and what the
suite could not bring about). The suite of 0.27.7 with every interface, in WebKit 27.2, Firefox 159, Chromium 159 and Node:
588 held, 3 did not hold, which are about `openkal.debug`.

Luban OS 2026.12.31.1, as xlings installs it, unmodified, over a volume of 190 MB in WebKit 27.2: the page is ready in 1.7 s
the first time, when it is given the files, and in 25 ms after that; `luban --version`, which goes through xlings' command,
a launch record and the image, 0.25 s; `luban me` 0.30 s; `xlings install` of a package of 4.9 MB 2.5 s. Paired with a
computer by the line that `luban node pair` shows there, each runs commands at the other (`luban at`): from the page
through the carrier, and to the page over the connection it made, since a carrier opens no port.

busybox 1.37 as Alpine builds it, a program of Linux linked with musl, made into an image and translated by okbc: `ls -la`
0.03 s; its shell begins a subshell, which is a copy of itself, in 6 ms, and runs three programs in a pipe in 60 ms.

clang 23.1 with lld as one image of 49 MB of machine code (a trial build, `-Os`), translated: 104 files of nine C and C++
libraries at the six levels from `-O0` to `-Oz` give, in Node, the 624 objects the same compiler gives natively, byte for byte, in
twice (large files) to three times (small ones) the time. In WebKit a program that imports `std` is compiled, linked,
translated and run in 2.3 s; the page's process then holds 1.0 GB, and after many such runs 1.2 to 1.4 GB. Of that the
compiler's module takes 0.5 GB.

An editor session of clangd 23 (42 MB of machine code, unmodified, translated) over a file of 100,000 lines, in a
worker of WebKit 27.2: 0.2 s to start, 3.5 s until the diagnostics and the highlighting of the opened file, 3.0 s after
each change; natively, by okrun, 1.4 s. In WebKit on an Apple Silicon Mac: 5.6 to 6.4 s, natively 2.0 s.
