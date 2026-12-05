#!/bin/bash
# Manual system tray check: runs mortar + mortarbar in a nested Xephyr, isolated
# from your real session (own X display, config dir and IPC socket).
#
#   tests/try-tray.sh [--build DIR] [--config FILE] [--apps] [--hold]
#
#   --build DIR    build directory (default: ./build)
#   --config FILE  config.scm to run with (default: the repo's config.scm);
#                  e.g. ~/Projects/mortar-dotfiles/config/mortar/config.scm
#   --apps         also start real tray applets if installed (nm-applet, blueman-applet, pasystray)
#   --hold         keep the nested session open until Ctrl-C so you can look at it
set -u
root="$(cd "$(dirname "$0")/.." && pwd)"
build="$root/build"; config="$root/config.scm"; apps=0; hold=0
while [ $# -gt 0 ]; do
    case "$1" in
        --build) build="$(cd "$2" && pwd)"; shift 2 ;;
        --config) config="$(cd "$(dirname "$2")" && pwd)/$(basename "$2")"; shift 2 ;;
        --apps) apps=1; shift ;;
        --hold) hold=1; shift ;;
        -h|--help) sed -n '2,12p' "$0"; exit 0 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
done
for f in "$build/mortar" "$build/mortarbar" "$build/test-systray-client" "$config"; do
    [ -e "$f" ] || { echo "missing $f (run ninja -C $build)" >&2; exit 2; }
done
command -v Xephyr >/dev/null || { echo "Xephyr not installed" >&2; exit 2; }

tmp="$(mktemp -d)"
pids=()
cleanup() { for p in "${pids[@]}"; do kill "$p" 2>/dev/null; done; wait 2>/dev/null; rm -rf "$tmp"; }
trap cleanup EXIT INT TERM

mkdir -p "$tmp/config/mortar" "$tmp/runtime"
cp "$config" "$tmp/config/mortar/config.scm"
chmod 700 "$tmp/runtime"
export XDG_CONFIG_HOME="$tmp/config" XDG_RUNTIME_DIR="$tmp/runtime" MORTARSOCK="$tmp/runtime/mortar.sock"
# The bar is found next to mortar, or on PATH.
export PATH="$build:$PATH"

Xephyr -displayfd 3 -screen 1280x800 -noreset 3>"$tmp/display" >/dev/null 2>&1 &
pids+=($!)
for _ in $(seq 100); do [ -s "$tmp/display" ] && break; sleep 0.1; done
[ -s "$tmp/display" ] || { echo "Xephyr did not start (is a display available?)" >&2; exit 1; }
export DISPLAY=":$(head -n1 "$tmp/display")"
echo "nested display $DISPLAY, config $config"

"$build/mortar" >"$tmp/mortar.log" 2>&1 &
pids+=($!)
sleep 1
kill -0 "${pids[1]}" 2>/dev/null || { echo "mortar exited:"; cat "$tmp/mortar.log"; exit 1; }

status=0
step() { printf '%-52s' "$1"; }
step "tray icons dock, lay out, hide and disappear"
if "$build/test-systray-client"; then echo ok; else echo FAIL; status=1; fi

if [ "$apps" = 1 ]; then
    for app in nm-applet blueman-applet pasystray; do
        if command -v "$app" >/dev/null; then "$app" >"$tmp/$app.log" 2>&1 & pids+=($!); echo "started $app"; fi
    done
    sleep 2
fi

if [ "$hold" = 1 ]; then
    echo "session running on $DISPLAY; press Ctrl-C to stop"
    wait "${pids[0]}"
fi
exit $status
