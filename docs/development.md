# Development

mortar builds on Linux and FreeBSD with a C++23 compiler, Meson, Ninja and pkg-config. Build dependencies are XCB, XCB Cursor, XCB RandR, XCB Render, XCB Shape, XCB XFixes, XCB XKB, xkbcommon-x11, Guile 3.0, PCRE2 (8-bit), jq, PangoCairo and Fontconfig development libraries. Meson looks for `libjq` through pkg-config, then falls back to the `jq` library.

Tests are enabled by default. They also require XCB Composite and XTest development files, Ruby, Xvfb and XKB data and utilities. Picom enables the compositor test, and xrandr is used by multimonitor tests. On Debian trixie, CI installs these packages:

```sh
apt-get install g++ clang meson ninja-build pkg-config guile-3.0-dev libxcb1-dev libxcb-cursor-dev libxcb-randr0-dev libxcb-render0-dev libxcb-shape0-dev libxcb-xfixes0-dev libxcb-composite0-dev libxcb-xkb-dev libxkbcommon-x11-dev libxcb-xtest0-dev libxtst-dev libjq-dev libpango1.0-dev libpcre2-dev ruby xvfb picom x11-xkb-utils x11-xserver-utils xkb-data
```

On FreeBSD, these packages provide the build and test dependencies:

```sh
pkg install meson ninja pkgconf libxcb xcb-util-cursor libxkbcommon guile3 pcre2 jq pango fontconfig ruby xorg-vfbserver xkbcomp xkeyboard-config
```

A C++23-capable compiler is required. The base-system Clang on the checked FreeBSD 15.2 system is version 21; other FreeBSD releases may need a newer compiler.

## Build and test

```sh
meson setup build
meson compile -C build
meson test -C build --print-errorlogs
```

X11 integration tests start their own Xvfb servers rather than using your desktop. Use `-Dtests=false` at setup to omit test targets and their dependencies. Install the binaries and example configuration with `meson install -C build`; Meson's prefix and datadir determine their destination. See the [user's guide](user-guide.md#getting-started) for session setup.

CI builds with GCC and Clang in debug and release modes, with warnings treated as errors and assertions disabled in release. It runs the full test suite serially. Reproduce one CI build with:

```sh
CXX=clang++ meson setup build-ci --buildtype=release -Db_ndebug=if-release -Dwerror=true
meson compile -C build-ci
meson test -C build-ci --num-processes 1 --print-errorlogs
```

## Sanitizers

CI uses GCC with AddressSanitizer and UndefinedBehaviorSanitizer and runs a selection of tests:

```sh
meson setup build-sanitize -Dwerror=true -Db_sanitize=address,undefined
meson compile -C build-sanitize
ASAN_OPTIONS=fast_unwind_on_malloc=0 LSAN_OPTIONS=suppressions="$PWD/tests/lsan.supp" UBSAN_OPTIONS=halt_on_error=1 meson test -C build-sanitize preview preview-compositor drag-burst drag-cross-output config size-hints layout workspaces keyboard actions status mortarbar --print-errorlogs
```

Set `CXX=g++` for setup if another compiler is the default. `fast_unwind_on_malloc=0` retains library frames in allocation stacks. The LeakSanitizer suppression matches any allocation stack containing `libguile-3.0.so`, including Guile process-global and iconv allocations. It also hides other leaks with a Guile frame, including leaks in mortar callbacks invoked by Guile. Leaks without a Guile frame and other ASan and UBSan errors remain reported. Revisit the suppression when Guile or its lifecycle changes.
