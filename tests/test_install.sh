#!/bin/sh
set -eu

BUILD_DIR=${1:?build directory is required}
SRC_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
STAGE=$(mktemp -d "${TMPDIR:-/tmp}/niri-powerctl-install.XXXXXX")
trap 'rm -rf "$STAGE"' EXIT HUP INT TERM

install_stage() {
    sh "$SRC_DIR/install.sh" --destdir "$STAGE" --build-dir "$BUILD_DIR" "$@" >/dev/null
}

install_stage

test -x "$STAGE/usr/local/bin/niri-powerctl"
test -x "$STAGE/usr/local/bin/niri-powerctl-helper"
test -L "$STAGE/usr/local/bin/npctl"
test -f "$STAGE/usr/local/share/man/man1/niri-powerctl.1"
test -f "$STAGE/usr/local/share/zsh/site-functions/_niri-powerctl"
test -f "$STAGE/usr/local/share/bash-completion/completions/niri-powerctl"
test -L "$STAGE/usr/local/share/bash-completion/completions/npctl"
test -f "$STAGE/usr/local/share/fish/vendor_completions.d/niri-powerctl.fish"
test -f "$STAGE/usr/local/share/doc/niri-powerctl/LICENSE"
test -f "$STAGE/usr/local/share/doc/niri-powerctl/CHANGELOG.md"
test -f "$STAGE/usr/local/share/doc/niri-powerctl/README.md"
test -x "$STAGE/usr/local/share/niri-powerctl/examples/display-niri.sh"
sh -n "$STAGE/usr/local/share/niri-powerctl/examples/display-niri.sh"
test -f "$STAGE/etc/niri-powerctl.conf"

printf 'SENTINEL\n' >> "$STAGE/etc/niri-powerctl.conf"
install_stage
grep -q '^SENTINEL$' "$STAGE/etc/niri-powerctl.conf"

sh "$SRC_DIR/install.sh" --uninstall --destdir "$STAGE" --build-dir "$BUILD_DIR" >/dev/null
test ! -e "$STAGE/usr/local/bin/niri-powerctl"
test ! -e "$STAGE/usr/local/bin/niri-powerctl-helper"
test ! -e "$STAGE/usr/local/bin/npctl"
test ! -e "$STAGE/usr/local/share/niri-powerctl/examples/display-niri.sh"
test -f "$STAGE/etc/niri-powerctl.conf"

sh "$SRC_DIR/install.sh" --uninstall --purge --destdir "$STAGE" --build-dir "$BUILD_DIR" >/dev/null
test ! -e "$STAGE/etc/niri-powerctl.conf"
