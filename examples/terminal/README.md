# A terminal in a page

A page whose machine has the files of a directory, and runs one of them, a shell for instance, in a terminal.

```
npm install
KERNEL=… ESBUILD=… SERVE=… node serve.ts DIRECTORY --network others
```

The directory has the files under `root/` and `settings.json`:

```json
{
  "start": ["/bin/sh"],
  "greeting": "a system\n",
  "variables": { "HOME": "/home", "PATH": "/home/.xlings/subos/default/bin" },
  "translator": "/bin/okbc",
  "lines": ["luban me"]
}
```

`translator` makes the module of an image that has none yet, `lines` are typed as the page begins, and with
`"shown": true` whoever serves the page is told what the screen shows.

The kernel starts openkal's images itself. A system that has xlings says so in `/home/.xlings/xlings.toml`, or xlings asks for
a runner that is a program of another system: `ok = "native"` in the table `[runners]`.

The files are fetched once and kept in the page's own volume: in parts of 4 MiB, several at a time. A part whose connection
is lost is asked for again, a page that is opened again goes on where it was, and of another set of files only what differs
is fetched. `--network others` lets the programs of the page reach the network from the machine that serves it, but not that
machine itself, for whoever knows the page's address, which has a word of its own at each start;
[what a carrier may do](../../docs/spec/carrier.md) says what that means. A page on another device needs https (`--host`,
`--key`, `--cert`), because it has no shared memory without.
