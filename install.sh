#!/bin/sh
set -eu

PREFIX=/usr/local
SRC_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

if [ "$(id -u)" -ne 0 ]; then
    echo "run as root: doas sh $0" >&2
    exit 1
fi

if [ ! -x "$SRC_DIR/build/powerctl" ] || [ ! -x "$SRC_DIR/build/powerctl-helper" ]; then
    cmake -S "$SRC_DIR" -B "$SRC_DIR/build" -G Ninja
    cmake --build "$SRC_DIR/build"
fi

if [ ! -x "$SRC_DIR/build/powerctl-helper" ]; then
    echo "error: powerctl-helper is not built; the c++23 port is incomplete (task 4)" >&2
    exit 1
fi

install -Dm755 "$SRC_DIR/build/powerctl" "$PREFIX/bin/powerctl"
install -Dm755 "$SRC_DIR/build/powerctl-helper" "$PREFIX/bin/powerctl-helper"

if getent group wheel >/dev/null 2>&1; then
    chown root:wheel "$PREFIX/bin/powerctl-helper"
else
    chown root:root "$PREFIX/bin/powerctl-helper"
fi
chmod 4750 "$PREFIX/bin/powerctl-helper"

if [ "$(stat -c %a "$PREFIX/bin/powerctl-helper")" != "4750" ]; then
    echo "warning: setuid bit did not stick on $PREFIX/bin/powerctl-helper (nosuid mount?)" >&2
fi

if [ -e /sys/class/power_supply/BAT0/charge_types ]; then
    echo "ideapad platform knobs: available"
else
    echo "warning: ideapad_laptop is not loaded; usb_charging knob will be skipped" >&2
    echo "  cd /usr/src/linux && make M=drivers/platform/x86/lenovo modules_install && depmod -a" >&2
    echo "  echo 'modules=\"ideapad_laptop\"' >> /etc/conf.d/modules" >&2
fi

install -Dm644 "$SRC_DIR/man/powerctl.1" /usr/share/man/man1/powerctl.1

if [ -d /usr/share/zsh/site-functions ]; then
    "$PREFIX/bin/powerctl" completion zsh > /usr/share/zsh/site-functions/_powerctl
fi
if [ -d /usr/share/bash-completion/completions ]; then
    "$PREFIX/bin/powerctl" completion bash > /usr/share/bash-completion/completions/powerctl
fi

if [ ! -f /etc/powerctl.conf ]; then
    install -Dm644 "$SRC_DIR/etc/powerctl.conf" /etc/powerctl.conf
fi

if command -v powerprofilesctl >/dev/null 2>&1; then
    powerprofilesctl configure-action --disable trickle_charge >/dev/null 2>&1 || true
fi

TARGET_USER=${DOAS_USER:-${SUDO_USER:-}}
if [ -n "$TARGET_USER" ]; then
    HOME_DIR=$(getent passwd "$TARGET_USER" | cut -d: -f6)
else
    HOME_DIR=${HOME:-}
fi

if [ -n "$HOME_DIR" ] && [ -f "$HOME_DIR/.config/niri/config.kdl" ]; then
    CONFIG="$HOME_DIR/.config/niri/config.kdl"
    cp "$CONFIG" "$CONFIG.bak.$(date +%Y%m%d%H%M%S)"
    if ! grep -q 'include "power-mode.kdl"' "$CONFIG"; then
        printf '\ninclude "power-mode.kdl"\n' >> "$CONFIG"
    fi
    if ! grep -q 'spawn-at-startup "powerctl" "watch"' "$CONFIG"; then
        printf 'spawn-at-startup "powerctl" "watch"\n' >> "$CONFIG"
    fi
    if [ ! -f "$HOME_DIR/.config/niri/power-mode.kdl" ]; then
        : > "$HOME_DIR/.config/niri/power-mode.kdl"
    fi
    if [ -n "$TARGET_USER" ]; then
        chown "$TARGET_USER" "$CONFIG" "$HOME_DIR/.config/niri/power-mode.kdl"
    fi
fi

echo "installed:"
ls -l "$PREFIX/bin/powerctl" "$PREFIX/bin/powerctl-helper"
echo
echo "next steps:"
echo "  1. as user: powerctl session set auto && powerctl status"
echo "  2. relogin so niri picks up the include and starts the daemon"
echo "  3. after later updates: powerctl watch reload"
