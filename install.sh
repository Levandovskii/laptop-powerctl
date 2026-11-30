#!/bin/sh
set -eu

PREFIX=/usr/local
SRC_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

if [ "$(id -u)" -ne 0 ]; then
    echo "run as root (sudo or doas): sh $0" >&2
    exit 1
fi

if [ ! -x "$SRC_DIR/build/niri-powerctl" ] || [ ! -x "$SRC_DIR/build/niri-powerctl-helper" ]; then
    cmake -S "$SRC_DIR" -B "$SRC_DIR/build" -G Ninja
    cmake --build "$SRC_DIR/build"
fi

if [ ! -x "$SRC_DIR/build/niri-powerctl-helper" ]; then
    echo "error: niri-powerctl-helper is not built; run cmake --build build first" >&2
    exit 1
fi

install -Dm755 "$SRC_DIR/build/niri-powerctl" "$PREFIX/bin/niri-powerctl"
ln -sf niri-powerctl "$PREFIX/bin/npctl"
install -Dm755 "$SRC_DIR/build/niri-powerctl-helper" "$PREFIX/bin/niri-powerctl-helper"

if getent group wheel >/dev/null 2>&1; then
    HELPER_GROUP=wheel
elif getent group sudo >/dev/null 2>&1; then
    HELPER_GROUP=sudo
else
    HELPER_GROUP=root
fi
chown "root:$HELPER_GROUP" "$PREFIX/bin/niri-powerctl-helper"
chmod 4750 "$PREFIX/bin/niri-powerctl-helper"

if [ "$(stat -c %a "$PREFIX/bin/niri-powerctl-helper")" != "4750" ]; then
    echo "warning: setuid bit did not stick on $PREFIX/bin/niri-powerctl-helper (nosuid mount?)" >&2
fi

install -Dm644 "$SRC_DIR/man/niri-powerctl.1" /usr/share/man/man1/niri-powerctl.1

if [ -d /usr/share/zsh/site-functions ]; then
    "$PREFIX/bin/niri-powerctl" completion zsh > /usr/share/zsh/site-functions/_niri-powerctl
    ln -sf _niri-powerctl /usr/share/zsh/site-functions/_npctl
fi
if [ -d /usr/share/bash-completion/completions ]; then
    "$PREFIX/bin/niri-powerctl" completion bash > /usr/share/bash-completion/completions/niri-powerctl
    ln -sf niri-powerctl /usr/share/bash-completion/completions/npctl
    if [ ! -r /usr/share/bash-completion/bash_completion ]; then
        echo "note: app-shells/bash-completion is not installed, so the installed file is not" >&2
        echo "      loaded automatically. Add this line to ~/.bashrc or install the package:" >&2
        echo "      . /usr/share/bash-completion/completions/niri-powerctl" >&2
    fi
fi
if [ -d /usr/share/fish/vendor_completions.d ]; then
    "$PREFIX/bin/niri-powerctl" completion fish > /usr/share/fish/vendor_completions.d/niri-powerctl.fish
fi

if [ ! -f /etc/niri-powerctl.conf ]; then
    install -Dm644 "$SRC_DIR/etc/niri-powerctl.conf" /etc/niri-powerctl.conf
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
    if ! grep -q 'spawn-at-startup "niri-powerctl" "watch"' "$CONFIG"; then
        printf 'spawn-at-startup "niri-powerctl" "watch"\n' >> "$CONFIG"
    fi
    if [ ! -f "$HOME_DIR/.config/niri/power-mode.kdl" ]; then
        : > "$HOME_DIR/.config/niri/power-mode.kdl"
    fi
    if [ -n "$TARGET_USER" ]; then
        chown "$TARGET_USER" "$CONFIG" "$HOME_DIR/.config/niri/power-mode.kdl"
    fi
fi

echo "installed:"
ls -l "$PREFIX/bin/niri-powerctl" "$PREFIX/bin/niri-powerctl-helper"
echo
echo "next steps:"
echo "  1. as user: niri-powerctl session set auto && niri-powerctl status"
echo "  2. relogin so niri picks up the include and starts the daemon"
echo "  3. after later updates: niri-powerctl watch reload"
