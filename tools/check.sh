#!/usr/bin/env bash
# Builds what is here and checks it: tools/check.sh [format] [types] [carrier] [node] [webkit] [firefox] [chromium] [ipad]
# Without a word it does all of them but the last, which needs a Mac with Xcode. The tools are those of xlings.toml.
set -euo pipefail
cd "$(dirname "$0")/.."
here=$PWD
asked=" ${*:-format types carrier node webkit firefox chromium} "
wants() { [[ $asked == *" $1 "* ]]; }

if wants format; then
  git ls-files '*.cpp' '*.cppm' | xargs clang-format --dry-run --Werror
fi
if wants types; then
  tsc -p web
  (cd examples/terminal && { [ -d node_modules ] || npm ci --no-audit --no-fund; } && tsc -p .)
fi
if wants carrier; then (cd modules/carrier && mcpp test); fi

if wants node || wants webkit || wants firefox || wants chromium || wants ipad; then
  mcpp build --target wasm32-emscripten --profile release
  (cd apps/serve && mcpp build --profile release)
  (cd modules/tls && mcpp build --target wasm32-emscripten --profile release)
  work=$(mktemp -d)
  trap 'rm -rf "$work"' EXIT
  export KERNEL=$here/target/wasm32-emscripten/release/bin/kernel.wasm
  export TLS=$here/modules/tls/target/wasm32-emscripten/release/bin/tls.wasm
  export GUEST=$work/guest.wasm RANDOM_GUEST=$work/random.wasm
  SERVE=$(find "$here"/apps/serve/target/*/release/bin -name 'openkal-web-serve*' -type f | head -1)
  ESBUILD=$(command -v esbuild)
  export SERVE ESBUILD
  bash web/tests/build-guest.sh "$(em-config LLVM_ROOT)/clang" "$KERNEL" "$work"
fi
if wants node; then
  for of in names page-network http tls machine; do node --test "web/tests/$of.test.ts"; done
fi
if wants webkit; then
  # The package's script knows the variant that needs no screen, and where the frameworks lie on macOS.
  version=$(sed -n 's/^playwright-webkit = "\(.*\)"$/\1/p' xlings.toml)
  node web/tests/browser.ts -- "${XLINGS_HOME:-$HOME/.xlings}/data/xpkgs/xim-x-playwright-webkit/$version/pw_run.sh" --headless
fi
if wants firefox; then node web/tests/browser.ts -- playwright-firefox --headless --no-remote --profile "$(mktemp -d "$work/XXXXXX")"; fi
if wants chromium; then
  node web/tests/browser.ts -- playwright-chromium-headless-shell --no-sandbox --user-data-dir="$(mktemp -d "$work/XXXXXX")"
fi
if wants ipad; then
  # Safari of a simulated iPad, which has this machine's loopback. Its engine is the device's; its speed and memory are not.
  device=$(xcrun simctl list devices available | grep -E '^ +iPad' | tail -1 | grep -oE '[0-9A-F]{8}(-[0-9A-F]{4}){3}-[0-9A-F]{12}')
  xcrun simctl list devices available | grep -B 100 "$device" | grep -E '^-- iOS|'"$device" | tail -2
  xcrun simctl bootstatus "$device" -b > /dev/null
  # Safari's first start takes longer there than `openurl' waits: it is started by a page nobody serves.
  for attempt in 1 2 3 4 5 6 7 8 9 10 11 12; do if xcrun simctl openurl "$device" http://localhost/; then break; fi; sleep 10; done
  # What the machines of a page had of memory comes back late there, so the cases are shared by several pages.
  if ! PAGES=4 node web/tests/browser.ts -- bash -c 'xcrun simctl openurl "$0" "$1" && exec sleep 600' "$device"; then
    sleep 10  # the system writes its reports of what crashed
    find "$HOME/Library/Logs/DiagnosticReports" -name '*.ips' -newer "$work/guest.wasm" -exec node web/tests/crash.ts {} +
    exit 1
  fi
  xcrun simctl shutdown "$device"
fi
