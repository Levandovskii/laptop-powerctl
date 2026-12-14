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

Install laptop-powerctl from an existing build directory.

options:
  --prefix DIR      install prefix (default: /usr/local)
  --destdir DIR     staging root for packages (default: empty)
  --build-dir DIR   build directory (default: <source>/build)
  --uninstall       remove files recorded in install_manifest.txt
  --purge           with --uninstall, also remove /etc/laptop-powerctl.conf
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

configured_sysconfdir() {
    value=$(sed -n 's/^LAPTOP_POWERCTL_SYSCONFDIR:PATH=//p' \
        "$BUILD_DIR/CMakeCache.txt" 2>/dev/null || :)
    printf '%s\n' "${value:-/etc}"
}

init_script_installed() {
    [ -f "$(configured_sysconfdir)/init.d/laptop-powerctl-boot" ]
}

report_systemd_service() {
    if systemctl is-enabled --quiet laptop-powerctl-boot.service 2>/dev/null; then
        return 0
    fi
    cat <<EOF

To apply the power policy once at boot, enable the systemd unit:

  systemctl enable laptop-powerctl-boot.service
EOF
}

report_openrc_service() {
    init_script_installed || return 0
    if rc-update show default 2>/dev/null | grep -q laptop-powerctl-boot; then
        return 0
    fi
    cat <<EOF

To apply the power policy once at boot, add the oneshot to the default runlevel:

  rc-update add laptop-powerctl-boot default
EOF
}

report_boot_service() {
    if [ -d /run/systemd/system ] && command -v systemctl >/dev/null 2>&1; then
        report_systemd_service
    elif command -v rc-update >/dev/null 2>&1; then
        report_openrc_service
    fi
    return 0
}

reload_udev_rules() {
    [ "$DRY_RUN" -eq 0 ] || return 0
    [ -z "$DESTDIR" ] || return 0
    command -v udevadm >/dev/null 2>&1 || return 0
    udevadm control --reload-rules 2>/dev/null || :
}

config_missing_keys() {
    sample=$1
    config=$2
    [ -f "$sample" ] && [ -f "$config" ] || return 1
    awk '
        function key(line,   k) {
            if (line ~ /^[[:space:]]*#/) return ""
            if (index(line, "=") == 0) return ""
            k = substr(line, 1, index(line, "=") - 1)
            gsub(/[[:space:]]/, "", k)
            return k
        }
        FNR == NR { if ((k = key($0)) != "") expected[k] = 1; next }
        { if ((k = key($0)) != "") delete expected[k] }
        END { for (k in expected) print k }
    ' "$sample" "$config" | sort -u
}

report_config_gaps() {
    config=$(configured_sysconfdir)/laptop-powerctl.conf
    sample=$SRC_DIR/etc/laptop-powerctl.conf
    [ -f "$config" ] || return 0
    missing=$(config_missing_keys "$sample" "$config" || :)
    [ -n "$missing" ] || return 0
    echo
    echo "The installed $config predates the current sample; these keys are missing:"
    printf '%s\n' "$missing" | sed 's/^/  /'
    echo "Missing keys use their defaults; run 'laptop-powerctl config show' to see them."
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

manifest_path_valid() {
    case "$1" in
        ''|-*)
            return 1
            ;;
    esac
    case "$1" in
        /*) ;;
        *) return 1 ;;
    esac
    [ "$1" != "/" ] || return 1
    case "$1" in
        *"/../"*|*"/..")
            return 1
            ;;
    esac
    return 0
}

if [ "$UNINSTALL" -eq 1 ]; then
    MANIFEST="$BUILD_DIR/install_manifest.txt"
    [ -f "$MANIFEST" ] || die "no install manifest at $MANIFEST; run the installer first"
    MANIFEST_PREFIX=
    HAVE_MANIFEST_PREFIX=0
    CONFIG_ENTRY=
    while IFS= read -r file || [ -n "$file" ]; do
        manifest_path_valid "$file" || die "unsafe path in the install manifest: $file"
        case "$file" in
            */bin/laptop-powerctl)
                if [ "$HAVE_MANIFEST_PREFIX" -eq 0 ]; then
                    MANIFEST_PREFIX=${file%/bin/laptop-powerctl}
                    HAVE_MANIFEST_PREFIX=1
                fi
                ;;
            */laptop-powerctl.conf)
                if [ -z "$CONFIG_ENTRY" ]; then
                    CONFIG_ENTRY=$file
                fi
                ;;
        esac
    done < "$MANIFEST"
    if [ "$HAVE_MANIFEST_PREFIX" -eq 0 ]; then
        MANIFEST_PREFIX=$PREFIX
    fi
    [ -n "$MANIFEST_PREFIX" ] ||
        die "the install manifest has an empty prefix"
    [ "$MANIFEST_PREFIX" != "/" ] ||
        die "the install manifest has the root prefix"
    INIT_ENTRY=
    if [ -n "$CONFIG_ENTRY" ]; then
        INIT_ENTRY="${CONFIG_ENTRY%/laptop-powerctl.conf}/init.d/laptop-powerctl-boot"
    fi
    while IFS= read -r file || [ -n "$file" ]; do
        allowed=0
        case "$file" in
            "$MANIFEST_PREFIX"/*) allowed=1 ;;
        esac
        if [ "$allowed" -eq 0 ] && [ -n "$CONFIG_ENTRY" ] &&
           [ "$file" = "$CONFIG_ENTRY" ]; then
            allowed=1
        fi
        if [ "$allowed" -eq 0 ] && [ -n "$INIT_ENTRY" ] &&
           [ "$file" = "$INIT_ENTRY" ]; then
            allowed=1
        fi
        if [ "$allowed" -eq 0 ]; then
            die "refusing an unexpected path in the install manifest: $file"
        fi
    done < "$MANIFEST"
    if [ "$DRY_RUN" -eq 0 ] && [ -z "$DESTDIR" ] && [ "$(id -u)" -ne 0 ]; then
        die "run --uninstall as root (sudo/doas) or with --destdir"
    fi
    while IFS= read -r file || [ -n "$file" ]; do
        target=$file
        if [ -n "$DESTDIR" ]; then
            case "$file" in
                "$DESTDIR"/*) ;;
                /*) target="$DESTDIR$file" ;;
            esac
        fi
        if [ -n "$CONFIG_ENTRY" ] && [ "$file" = "$CONFIG_ENTRY" ]; then
            if [ "$PURGE" -eq 0 ]; then
                echo "keeping $target (use --purge to remove it)"
            fi
            continue
        fi
        if [ "$DRY_RUN" -eq 1 ]; then
            echo "would remove $target"
        else
            rm -f -- "$target"
        fi
    done < "$MANIFEST"
    reload_udev_rules
    for file in \
        "$DESTDIR$MANIFEST_PREFIX/bin/lpctl" \
        "$DESTDIR$MANIFEST_PREFIX/share/bash-completion/completions/lpctl" \
        "$DESTDIR$MANIFEST_PREFIX/share/zsh/site-functions/_lpctl"; do
        if [ -e "$file" ] || [ -L "$file" ]; then
            if [ "$DRY_RUN" -eq 1 ]; then
                echo "would remove $file"
            else
                rm -f -- "$file"
            fi
        fi
    done
    if [ "$PURGE" -eq 1 ] && [ -n "$CONFIG_ENTRY" ]; then
        CONFIG="$DESTDIR$CONFIG_ENTRY"
        if [ -e "$CONFIG" ] || [ -L "$CONFIG" ]; then
            if [ "$DRY_RUN" -eq 1 ]; then
                echo "would remove $CONFIG"
            else
                rm -f -- "$CONFIG"
            fi
        fi
    fi
    if [ "$DRY_RUN" -eq 1 ]; then
        echo "dry run: would uninstall laptop-powerctl from $DESTDIR$MANIFEST_PREFIX"
    else
        echo "uninstalled laptop-powerctl from $DESTDIR$MANIFEST_PREFIX"
    fi
    exit 0
fi

if [ "$DRY_RUN" -eq 0 ] && [ -z "$DESTDIR" ] && [ "$(id -u)" -ne 0 ]; then
    die "run as root (sudo/doas) or use --destdir for a staged install"
fi

command -v "$CMAKE" >/dev/null 2>&1 || die "cmake not found"

for binary in laptop-powerctl laptop-powerctl-helper; do
    [ -x "$BUILD_DIR/$binary" ] || die "missing $BUILD_DIR/$binary; build first with:
  cmake -S \"$SRC_DIR\" -B \"$BUILD_DIR\" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
  cmake --build \"$BUILD_DIR\""
done
for completion in _laptop-powerctl laptop-powerctl.bash laptop-powerctl.fish; do
    [ -f "$BUILD_DIR/completions/$completion" ] || die "missing $BUILD_DIR/completions/$completion; rebuild the project"
done
[ -f "$BUILD_DIR/man/laptop-powerctl.1" ] || die "missing $BUILD_DIR/man/laptop-powerctl.1; rebuild the project"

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
HELPER="$DESTDIR$PREFIX/bin/laptop-powerctl-helper"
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

if [ "$DRY_RUN" -eq 1 ]; then
    echo
    echo "Dry run: nothing was installed."
    exit 0
fi

if [ -n "$DESTDIR" ]; then
    echo "Staged under $DESTDIR. Set root:<wheel|sudo> and mode 4750 on $PREFIX/bin/laptop-powerctl-helper; no user configuration was touched."
    exit 0
fi

reload_udev_rules

echo
echo "Installed laptop-powerctl in $PREFIX."

report_boot_service
report_config_gaps

if pgrep -f '[l]aptop-powerctl watch' >/dev/null 2>&1; then
    echo
    echo "laptop-powerctl watch is running; restart it to pick up the new binary."
    exit 0
fi

cat <<EOF

Last step, as your desktop user: start the daemon together with your session, for example

  laptop-powerctl watch

For niri:

  spawn-at-startup "laptop-powerctl" "watch"
EOF
