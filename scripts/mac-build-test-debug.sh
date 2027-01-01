#!/bin/bash
# Builds the mod and loader for local testing on a Mac, then runs or debugs them.
set -euo pipefail

usage() {
  cat <<EOF
Usage: $(basename "$0") [OPTIONS] [ACTION]

Actions:
  build       Build the mod and loader (default)
  run         Build, then run the game through the loader. Crashes leave system crash reports.
  debug       Build, then run under lldb. lldb catches crashes, so no crash report is written.
  crashlogs   List recent crash reports for the loader and game
  clean       Remove .zig-cache and zig-out

Options:
  -m, --mode MODE   releasedbg (default; optimized with symbols), debug, or release
  -a, --arch ARCH   arm64, x86_64 or universal (default: this Mac's)
  -c, --clean       Clean before building
  -h, --help        Show this help
EOF
}

MODE=releasedbg
ARCH="$(uname -m)"
ACTION=build
CLEAN=false
while (($#)); do
  case "$1" in
    -m | --mode) MODE="$2" && shift 2 ;;
    -a | --arch) ARCH="$2" && shift 2 ;;
    -c | --clean) CLEAN=true && shift ;;
    -h | --help) usage && exit 0 ;;
    build | run | debug | crashlogs | clean) ACTION="$1" && shift ;;
    *) echo "Unknown option: $1" >&2 && usage && exit 1 ;;
  esac
done

case "$MODE" in
  debug) OPTIMIZE=Debug STRIP=false ;;
  release) OPTIMIZE=ReleaseFast STRIP=true ;;
  releasedbg) OPTIMIZE=ReleaseFast STRIP=false ;;
  *) echo "Invalid mode: $MODE (debug, release, releasedbg)" >&2 && exit 1 ;;
esac

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
PREFIX="zig-out/$ARCH/$MODE"
LOADER="$PREFIX/bin/stfc-community-mod-loader"

build() {
  local zver
  zver="$(zig version)"
  case "$zver" in
    0.16.*|0.17.*) ;;
    *) echo "Zig 0.16 or 0.17 is required (found $zver)" >&2; exit 1 ;;
  esac
  if [[ "$ARCH" == universal ]]; then
    zig build macos-universal -Doptimize="$OPTIMIZE" -Dstrip="$STRIP" --prefix "$PREFIX"
  else
    local target="$ARCH"
    if [[ "$ARCH" == arm64 ]]; then
      target=aarch64
    fi
    # Keep in step with macos_min in zig/ctx.zig.
    zig build -Dtarget="$target-macos.14.6" -Doptimize="$OPTIMIZE" -Dstrip="$STRIP" --prefix "$PREFIX"
  fi
  # The loader injects the dylib that sits next to it.
  cp "$PREFIX/lib/libstfc-community-mod.dylib" "$PREFIX/bin/"
}

run() {
  echo "Crash reports go to ~/Library/Logs/DiagnosticReports; list them with: $(basename "$0") crashlogs"
  echo "Game log stream: log stream --predicate 'process == \"Star Trek Fleet Command\"' --level debug"
  "$LOADER"
}

debug() {
  # The loader execs the game; lldb follows the exec, so the game itself runs under the debugger.
  lldb -o "settings set target.process.stop-on-exec false" -o "settings set stop-line-count-before 3" \
    -o "settings set stop-line-count-after 3" -- "$LOADER"
}

crashlogs() {
  local reports="$HOME/Library/Logs/DiagnosticReports"
  local found
  found="$(ls -t "$reports"/{stfc-community-mod-loader,*"Star Trek Fleet Command"}*.{crash,ips} \
    2>/dev/null | head -10 || true)"
  if [[ -z "$found" ]]; then
    echo "No crash reports in $reports"
    return
  fi
  echo "$found"
  local newest
  newest="$(head -1 <<<"$found")"
  read -p "View $newest? [y/N] " -n 1 -r
  echo
  if [[ $REPLY =~ ^[Yy]$ ]]; then
    less "$newest"
  fi
}

clean() {
  rm -rf "$ROOT/.zig-cache" "$ROOT/zig-out"
}

if [[ "$CLEAN" == true && "$ACTION" != clean ]]; then
  clean
fi
# Separate commands, not `build && run`: set -e does not apply inside a function called on the left of &&, so a
# failed build would go on to run a stale one.
case "$ACTION" in
  build) build ;;
  run)
    build
    run
    ;;
  debug)
    build
    debug
    ;;
  crashlogs) crashlogs ;;
  clean) clean ;;
esac
