#!/bin/sh
set -eu

umask 022
LC_ALL=C
export LC_ALL

SRC_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PREFIX=${PREFIX:-/usr/local}
DESTDIR=${DESTDIR:-}
BUILD_DIR=${BUILD_DIR:-$SRC_DIR/build}
CMAKE=${CMAKE:-cmake}

DRY_RUN=0
UNINSTALL=0
PURGE=0

usage() {
    cat <<EOF
usage: $0 [options]

Install niri-powerctl from an existing build directory.

options:
  --prefix DIR      install prefix (default: /usr/local)
  --destdir DIR     staging root for packages (default: empty)
  --build-dir DIR   build directory (default: <source>/build)
  --uninstall       remove files recorded in install_manifest.txt
  --purge           with --uninstall, also remove /etc/niri-powerctl.conf
  --dry-run         print the actions without changing files
  -h, --help        print this help

The build must be done as your user first:
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
  cmake --build build

The script does not edit ~/.config; it prints only the user steps that are still missing.
EOF
}

die() {
    echo "install.sh: error: $*" >&2
    exit 1
}

run() {
    if [ "$DRY_RUN" -eq 1 ]; then
        printf 'would run:'
        printf ' %s' "$@"
        printf '\n'
        return 0
    fi
    "$@"
}

while [ $# -gt 0 ]; do
    case $1 in
        --prefix)
            [ $# -ge 2 ] || die "--prefix needs a directory"
            PREFIX=$2
            shift 2
            ;;
        --prefix=*)
            PREFIX=${1#*=}
            shift
            ;;
        --destdir)
            [ $# -ge 2 ] || die "--destdir needs a directory"
            DESTDIR=$2
            shift 2
            ;;
        --destdir=*)
            DESTDIR=${1#*=}
            shift
            ;;
        --build-dir)
            [ $# -ge 2 ] || die "--build-dir needs a directory"
            BUILD_DIR=$2
            shift 2
            ;;
        --build-dir=*)
            BUILD_DIR=${1#*=}
            shift
            ;;
        --uninstall)
            UNINSTALL=1
            shift
            ;;
        --purge)
            PURGE=1
            shift
            ;;
        --dry-run)
            DRY_RUN=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            die "unknown option \"$1\"; run $0 --help"
            ;;
    esac
done

PREFIX=${PREFIX%/}
DESTDIR=${DESTDIR%/}
[ -n "$PREFIX" ] || die "the install prefix is empty"
if [ "$PURGE" -eq 1 ] && [ "$UNINSTALL" -eq 0 ]; then
    die "--purge requires --uninstall"
fi

if [ "$UNINSTALL" -eq 1 ]; then
    MANIFEST="$BUILD_DIR/install_manifest.txt"
    [ -f "$MANIFEST" ] || die "no install manifest at $MANIFEST; run the installer first"
    if [ "$DRY_RUN" -eq 0 ] && [ -z "$DESTDIR" ] && [ "$(id -u)" -ne 0 ]; then
        die "run --uninstall as root (sudo/doas) or with --destdir"
    fi
    while IFS= read -r file; do
        [ -n "$file" ] || continue
        target=$file
        if [ -n "$DESTDIR" ]; then
            case "$file" in
                "$DESTDIR"/*) ;;
                /*) target="$DESTDIR$file" ;;
            esac
        fi
        case "$target" in
            */etc/niri-powerctl.conf)
                if [ "$PURGE" -eq 0 ]; then
                    echo "keeping $target (use --purge to remove it)"
                    continue
                fi
                ;;
        esac
        if [ "$DRY_RUN" -eq 1 ]; then
            echo "would remove $target"
        else
            rm -f "$target"
        fi
    done < "$MANIFEST"
    for file in \
        "$DESTDIR$PREFIX/bin/npctl" \
        "$DESTDIR$PREFIX/share/bash-completion/completions/npctl" \
        "$DESTDIR$PREFIX/share/zsh/site-functions/_npctl" \
        /usr/share/man/man1/niri-powerctl.1 \
        /usr/share/zsh/site-functions/_niri-powerctl \
        /usr/share/zsh/site-functions/_npctl \
        /usr/share/bash-completion/completions/niri-powerctl \
        /usr/share/bash-completion/completions/npctl \
        /usr/share/fish/vendor_completions.d/niri-powerctl.fish; do
        if [ -n "$DESTDIR" ]; then
            case "$file" in
                /usr/share/*) continue ;;
            esac
        fi
        if [ -e "$file" ] || [ -L "$file" ]; then
            if [ "$DRY_RUN" -eq 1 ]; then
                echo "would remove $file"
            else
                rm -f "$file"
            fi
        fi
    done
    if [ "$PURGE" -eq 1 ]; then
        CONFIG="$DESTDIR/etc/niri-powerctl.conf"
        if [ -e "$CONFIG" ]; then
            if [ "$DRY_RUN" -eq 1 ]; then
                echo "would remove $CONFIG"
            else
                rm -f "$CONFIG"
            fi
        fi
    fi
    if [ "$DRY_RUN" -eq 1 ]; then
        echo "dry run: would uninstall niri-powerctl from $DESTDIR$PREFIX"
    else
        echo "uninstalled niri-powerctl from $DESTDIR$PREFIX"
    fi
    exit 0
fi

if [ "$DRY_RUN" -eq 0 ] && [ -z "$DESTDIR" ] && [ "$(id -u)" -ne 0 ]; then
    die "run as root (sudo/doas) or use --destdir for a staged install"
fi

command -v "$CMAKE" >/dev/null 2>&1 || die "cmake not found"

for binary in niri-powerctl niri-powerctl-helper; do
    [ -x "$BUILD_DIR/$binary" ] || die "missing $BUILD_DIR/$binary; build first with:
  cmake -S \"$SRC_DIR\" -B \"$BUILD_DIR\" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
  cmake --build \"$BUILD_DIR\""
done
for completion in _niri-powerctl niri-powerctl.bash niri-powerctl.fish; do
    [ -f "$BUILD_DIR/completions/$completion" ] || die "missing $BUILD_DIR/completions/$completion; rebuild the project"
done
[ -f "$BUILD_DIR/man/niri-powerctl.1" ] || die "missing $BUILD_DIR/man/niri-powerctl.1; rebuild the project"

if [ -n "$DESTDIR" ]; then
    if [ "$DRY_RUN" -eq 1 ]; then
        echo "would run: DESTDIR=$DESTDIR $CMAKE --install $BUILD_DIR --prefix $PREFIX"
    else
        DESTDIR=$DESTDIR "$CMAKE" --install "$BUILD_DIR" --prefix "$PREFIX"
    fi
else
    run "$CMAKE" --install "$BUILD_DIR" --prefix "$PREFIX"
fi

TARGET_USER=${DOAS_USER:-${SUDO_USER:-}}
if [ "$TARGET_USER" = "root" ]; then
    TARGET_USER=
fi
TARGET_HOME=
if [ -n "$TARGET_USER" ]; then
    TARGET_HOME=$(getent passwd "$TARGET_USER" 2>/dev/null | cut -d: -f6)
fi

HELPER="$DESTDIR$PREFIX/bin/niri-powerctl-helper"
if [ -z "$DESTDIR" ]; then
    HELPER_GROUP=
    if [ -n "$TARGET_USER" ]; then
        for group in wheel sudo; do
            if getent group "$group" >/dev/null 2>&1 &&
               id -nG "$TARGET_USER" 2>/dev/null | tr ' ' '\n' | grep -qx "$group"; then
                HELPER_GROUP=$group
                break
            fi
        done
        [ -n "$HELPER_GROUP" ] || die "user $TARGET_USER is not in wheel or sudo; add the user to one of these groups"
    elif getent group wheel >/dev/null 2>&1; then
        HELPER_GROUP=wheel
    else
        HELPER_GROUP=root
        echo "warning: no wheel group; the helper is root:root and only root can use it" >&2
    fi

    if command -v findmnt >/dev/null 2>&1 &&
       findmnt -no OPTIONS --target "$PREFIX/bin" 2>/dev/null | grep -q nosuid; then
        die "$PREFIX/bin is on a nosuid mount; the setuid helper cannot work"
    fi
    run chown "root:$HELPER_GROUP" "$HELPER"
    run chmod 4750 "$HELPER"
    if [ "$DRY_RUN" -eq 0 ] && [ "$(stat -c %a "$HELPER")" != "4750" ]; then
        die "the setuid bit did not stick on $HELPER"
    fi
fi

if [ -z "$DESTDIR" ] && [ "$PREFIX" != "/usr" ]; then
    for old in \
        /usr/share/man/man1/niri-powerctl.1 \
        /usr/share/zsh/site-functions/_niri-powerctl \
        /usr/share/zsh/site-functions/_npctl \
        /usr/share/bash-completion/completions/niri-powerctl \
        /usr/share/bash-completion/completions/npctl \
        /usr/share/fish/vendor_completions.d/niri-powerctl.fish; do
        if [ -e "$old" ] || [ -L "$old" ]; then
            run rm -f "$old"
        fi
    done
fi

if [ "$DRY_RUN" -eq 1 ]; then
    echo
    echo "Dry run: nothing was installed."
    exit 0
fi

if [ -n "$DESTDIR" ]; then
    echo "Staged under $DESTDIR. Set root:<wheel|sudo> and mode 4750 on $PREFIX/bin/niri-powerctl-helper; no user configuration was touched."
    exit 0
fi

echo
echo "Installed niri-powerctl in $PREFIX."

if [ -z "$TARGET_HOME" ]; then
    cat <<EOF

As your desktop user:
  niri-powerctl session set auto
  add to ~/.config/niri/config.kdl if missing:
    include "power-mode.kdl"
    spawn-at-startup "niri-powerctl" "watch"
  relogin so niri reads the configuration
EOF
    exit 0
fi

CONFIG="$TARGET_HOME/.config/niri/config.kdl"
SESSION="$TARGET_HOME/.config/niri/power-mode.kdl"
NEED_SESSION=0
NEED_INCLUDE=0
NEED_SPAWN=0

[ -f "$SESSION" ] || NEED_SESSION=1
if [ -f "$CONFIG" ]; then
    grep -Eq '^[[:space:]]*include[[:space:]]+"power-mode\.kdl"' "$CONFIG" || NEED_INCLUDE=1
    grep -Eq '^[[:space:]]*spawn-at-startup[[:space:]]+"niri-powerctl"[[:space:]]+"watch"' "$CONFIG" || NEED_SPAWN=1
else
    NEED_INCLUDE=1
    NEED_SPAWN=1
fi

if [ "$NEED_SESSION" -eq 0 ] && [ "$NEED_INCLUDE" -eq 0 ] && [ "$NEED_SPAWN" -eq 0 ]; then
    echo "No user configuration changes are needed."
    exit 0
fi

echo
echo "As your desktop user:"
if [ "$NEED_SESSION" -ne 0 ]; then
    echo "  niri-powerctl session set auto"
fi
if [ "$NEED_INCLUDE" -ne 0 ] || [ "$NEED_SPAWN" -ne 0 ]; then
    if [ -f "$CONFIG" ]; then
        echo "  add to $CONFIG:"
    else
        echo "  create $CONFIG with:"
    fi
    if [ "$NEED_INCLUDE" -ne 0 ]; then
        echo '    include "power-mode.kdl"'
    fi
    if [ "$NEED_SPAWN" -ne 0 ]; then
        echo '    spawn-at-startup "niri-powerctl" "watch"'
    fi
fi
echo "  relogin so niri reads the configuration"
