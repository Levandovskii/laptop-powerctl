#!/bin/sh
set -eu

BUILD_DIR=${1:?build directory is required}
SRC_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
STAGE=$(mktemp -d "${TMPDIR:-/tmp}/laptop-powerctl-install.XXXXXX")
trap 'rm -rf "$STAGE"' EXIT HUP INT TERM

install_stage() {
    sh "$SRC_DIR/install.sh" --destdir "$STAGE" --build-dir "$BUILD_DIR" "$@" >/dev/null
}

install_stage

test -x "$STAGE/usr/local/bin/laptop-powerctl"
test -x "$STAGE/usr/local/bin/laptop-powerctl-helper"
test -L "$STAGE/usr/local/bin/lpctl"
test -f "$STAGE/usr/local/share/man/man1/laptop-powerctl.1"
test -f "$STAGE/usr/local/share/zsh/site-functions/_laptop-powerctl"
test -f "$STAGE/usr/local/share/bash-completion/completions/laptop-powerctl"
test -L "$STAGE/usr/local/share/bash-completion/completions/lpctl"
test -f "$STAGE/usr/local/share/fish/vendor_completions.d/laptop-powerctl.fish"
test -f "$STAGE/usr/local/share/doc/laptop-powerctl/LICENSE"
test -f "$STAGE/usr/local/share/doc/laptop-powerctl/CHANGELOG.md"
test -f "$STAGE/usr/local/share/doc/laptop-powerctl/README.md"
test -x "$STAGE/usr/local/share/laptop-powerctl/examples/display-niri.sh"
sh -n "$STAGE/usr/local/share/laptop-powerctl/examples/display-niri.sh"
test -f "$STAGE/etc/laptop-powerctl.conf"

CMAKE_PREFIX=$(sed -n 's/^CMAKE_INSTALL_PREFIX:PATH=//p' "$BUILD_DIR/CMakeCache.txt")
test -n "$CMAKE_PREFIX"
CMAKE_LIBDIR=$(sed -n 's/^CMAKE_INSTALL_LIBDIR:PATH=//p' "$BUILD_DIR/CMakeCache.txt")
test -n "$CMAKE_LIBDIR"
SYSTEMD_UNIT="$STAGE$CMAKE_PREFIX/lib/systemd/system/laptop-powerctl-boot.service"
test -f "$SYSTEMD_UNIT"
grep -qF "ExecStart=$CMAKE_PREFIX/bin/laptop-powerctl policy apply --source auto" "$SYSTEMD_UNIT"
grep -qF 'udevadm settle' "$SYSTEMD_UNIT"
UDEV_RULE="$STAGE$CMAKE_PREFIX/lib/udev/rules.d/90-laptop-powerctl-usb.rules"
test -f "$UDEV_RULE"
grep -qF "RUN+=\"$CMAKE_PREFIX/bin/laptop-powerctl-helper usb-autosuspend-device %k\"" "$UDEV_RULE"
INIT_SCRIPT="$STAGE/etc/init.d/laptop-powerctl-boot"
test -x "$INIT_SCRIPT"
sh -n "$INIT_SCRIPT"
test -x "$STAGE$CMAKE_PREFIX/bin/laptop-powerctl"
grep -qF "$CMAKE_PREFIX/bin/laptop-powerctl policy apply --source auto" "$INIT_SCRIPT"
grep -qF 'udevadm settle' "$INIT_SCRIPT"
grep -qF 'command -v udevadm' "$INIT_SCRIPT"
grep -q '^    use power-profiles-daemon$' "$INIT_SCRIPT"
grep -qF 'rc-update add laptop-powerctl-boot default' "$SRC_DIR/install.sh"
grep -qF 'systemctl enable laptop-powerctl-boot.service' "$SRC_DIR/install.sh"
grep -qF 'rc-update add laptop-powerctl-boot default' \
    "$STAGE/usr/local/share/doc/laptop-powerctl/README.md"
! grep -qF 'laptop-powerctl-boot boot' "$SRC_DIR/install.sh"
! grep -qF 'laptop-powerctl-boot boot' \
    "$STAGE/usr/local/share/doc/laptop-powerctl/README.md"

eval "$(sed -n '/^config_missing_keys()/,/^}/p' "$SRC_DIR/install.sh")"
GAP_DIR=$(mktemp -d)
printf 'ALPHA = 1\n# BETA = 2\nGAMMA =\n' > "$GAP_DIR/sample.conf"
printf 'ALPHA = 1\n' > "$GAP_DIR/config.conf"
test "$(config_missing_keys "$GAP_DIR/sample.conf" "$GAP_DIR/config.conf")" = "GAMMA"
printf 'ALPHA = 1\nGAMMA = 3\n' > "$GAP_DIR/config.conf"
test -z "$(config_missing_keys "$GAP_DIR/sample.conf" "$GAP_DIR/config.conf")"
rm -rf "$GAP_DIR"
grep -qF 'report_config_gaps' "$SRC_DIR/install.sh"
grep -qF 'predates the current sample' "$SRC_DIR/install.sh"

printf 'SENTINEL\n' >> "$STAGE/etc/laptop-powerctl.conf"
install_stage
grep -q '^SENTINEL$' "$STAGE/etc/laptop-powerctl.conf"

sh "$SRC_DIR/install.sh" --uninstall --destdir "$STAGE" --build-dir "$BUILD_DIR" >/dev/null
test ! -e "$STAGE/usr/local/bin/laptop-powerctl"
test ! -e "$STAGE/usr/local/bin/laptop-powerctl-helper"
test ! -e "$STAGE/usr/local/bin/lpctl"
test ! -e "$STAGE/usr/local/share/laptop-powerctl/examples/display-niri.sh"
test ! -e "$STAGE/etc/init.d/laptop-powerctl-boot"
test ! -e "$SYSTEMD_UNIT"
test ! -e "$UDEV_RULE"
test -f "$STAGE/etc/laptop-powerctl.conf"

sh "$SRC_DIR/install.sh" --uninstall --purge --destdir "$STAGE" --build-dir "$BUILD_DIR" >/dev/null
test ! -e "$STAGE/etc/laptop-powerctl.conf"
