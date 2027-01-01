#!/bin/bash
# The programs the runner's tests run, as modules. Arguments: a clang that writes WebAssembly, the kernel, and the
# directory guest.wasm and random.wasm are put in.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
names=$(mktemp -d)
trap 'rm -rf "$names"' EXIT
node -e '
  // The names of openkal that the kernel has lie in it as texts.
  const names = require("fs").readFileSync(process.argv[1], "latin1").match(/(?<=\0)kal_[a-z0-9_]+(?=\0)/g);
  for (const name of new Set(names)) console.log(`X(${name})`);
' "$2" > "$names/names.h"
for name in guest random; do
  "$1" --target=wasm32 -O2 -nostdlib -matomics -mbulk-memory -fno-builtin "-I$names" "$here/$name.c" -o "$3/$name.wasm" \
    -Xlinker --import-memory=okbc,memory -Xlinker --shared-memory -Xlinker --max-memory=4294967296 \
    -Xlinker --no-entry -Xlinker --global-base=65536 -Xlinker -z -Xlinker stack-size=16384
done
