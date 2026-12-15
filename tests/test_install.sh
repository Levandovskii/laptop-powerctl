#!/bin/sh
set -eu

BUILD_DIR=${1:?build directory is required}
SRC_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
STAGE=$(mktemp -d "${TMPDIR:-/tmp}/laptop-powerctl-install.XXXXXX")
STAGE2=$(mktemp -d "${TMPDIR:-/tmp}/laptop-powerctl-install.XXXXXX")
STAGE3=$(mktemp -d "${TMPDIR:-/tmp}/laptop-powerctl-install.XXXXXX")
STAGE4=$(mktemp -d "${TMPDIR:-/tmp}/laptop-powerctl-install.XXXXXX")
TAMPER=$(mktemp -d "${TMPDIR:-/tmp}/laptop-powerctl-install.XXXXXX")
WRAP=$(mktemp -d "${TMPDIR:-/tmp}/laptop-powerctl-install.XXXXXX")
trap 'rm -rf "$STAGE" "$STAGE2" "$STAGE3" "$STAGE4" "$TAMPER" "$WRAP"' EXIT HUP INT TERM

install_stage() {
    sh "$SRC_DIR/install.sh" --destdir "$STAGE" --build-dir "$BUILD_DIR" "$@" >/dev/null
}

create_foreign() {
    root=$1
    mkdir -p "$root/usr/share/man/man1" \
        "$root/usr/share/zsh/site-functions" \
        "$root/usr/share/bash-completion/completions" \
        "$root/usr/share/fish/vendor_completions.d"
    printf 'foreign\n' > "$root/usr/share/man/man1/laptop-powerctl.1"
    printf 'foreign\n' > "$root/usr/share/zsh/site-functions/_laptop-powerctl"
    printf 'foreign\n' > "$root/usr/share/bash-completion/completions/laptop-powerctl"
    printf 'foreign\n' > "$root/usr/share/fish/vendor_completions.d/laptop-powerctl.fish"
}

check_foreign() {
    root=$1
    grep -qxF foreign "$root/usr/share/man/man1/laptop-powerctl.1"
    grep -qxF foreign "$root/usr/share/zsh/site-functions/_laptop-powerctl"
    grep -qxF foreign "$root/usr/share/bash-completion/completions/laptop-powerctl"
    grep -qxF foreign "$root/usr/share/fish/vendor_completions.d/laptop-powerctl.fish"
}

create_foreign "$STAGE"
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
grep -qxF 'BATTERY_GPU = keep' "$STAGE/etc/laptop-powerctl.conf"
grep -qxF 'GPU_OFF_METHOD = auto' "$STAGE/etc/laptop-powerctl.conf"
check_foreign "$STAGE"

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
! grep -qF '/usr/share/' "$SRC_DIR/install.sh"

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
check_foreign "$STAGE"

sh "$SRC_DIR/install.sh" --uninstall --destdir "$STAGE" --build-dir "$BUILD_DIR" >/dev/null
test ! -e "$STAGE/usr/local/bin/laptop-powerctl"
test ! -e "$STAGE/usr/local/bin/laptop-powerctl-helper"
test ! -e "$STAGE/usr/local/bin/lpctl"
test ! -e "$STAGE/usr/local/share/laptop-powerctl/examples/display-niri.sh"
test ! -e "$STAGE/etc/init.d/laptop-powerctl-boot"
test ! -e "$SYSTEMD_UNIT"
test ! -e "$UDEV_RULE"
test -f "$STAGE/etc/laptop-powerctl.conf"
check_foreign "$STAGE"

sh "$SRC_DIR/install.sh" --uninstall --purge --destdir "$STAGE" --build-dir "$BUILD_DIR" >/dev/null
test ! -e "$STAGE/etc/laptop-powerctl.conf"

create_foreign "$STAGE2"
mkdir -p "$STAGE2/opt/lpctl/share/laptop-powerctl/examples"
printf 'keep\n' > "$STAGE2/opt/lpctl/share/laptop-powerctl/examples/foreign.sh"
OUTSIDE_PREFIX=/opt/lpctl
OUTSIDE_PREFIX_EXISTED=0
if [ -e "$OUTSIDE_PREFIX" ]; then
    OUTSIDE_PREFIX_EXISTED=1
fi

sh "$SRC_DIR/install.sh" --destdir "$STAGE2" --prefix /opt/lpctl \
    --build-dir "$BUILD_DIR" >/dev/null
test -x "$STAGE2/opt/lpctl/bin/laptop-powerctl"
test -x "$STAGE2/opt/lpctl/bin/laptop-powerctl-helper"
test -L "$STAGE2/opt/lpctl/bin/lpctl"
test -f "$STAGE2/opt/lpctl/share/man/man1/laptop-powerctl.1"
test -f "$STAGE2/opt/lpctl/share/zsh/site-functions/_laptop-powerctl"
test -f "$STAGE2/opt/lpctl/share/bash-completion/completions/laptop-powerctl"
test -L "$STAGE2/opt/lpctl/share/bash-completion/completions/lpctl"
test -f "$STAGE2/opt/lpctl/share/fish/vendor_completions.d/laptop-powerctl.fish"
test -f "$STAGE2/etc/laptop-powerctl.conf"
UNIT2="$STAGE2/opt/lpctl/lib/systemd/system/laptop-powerctl-boot.service"
UDEV2="$STAGE2/opt/lpctl/lib/udev/rules.d/90-laptop-powerctl-usb.rules"
INIT2="$STAGE2/etc/init.d/laptop-powerctl-boot"
MAN2="$STAGE2/opt/lpctl/share/man/man1/laptop-powerctl.1"
test -f "$UNIT2"
test -f "$UDEV2"
test -x "$INIT2"
sh -n "$INIT2"
test -f "$MAN2"
grep -qF 'ExecStart=/opt/lpctl/bin/laptop-powerctl policy apply --source auto' "$UNIT2"
grep -qF '/opt/lpctl/bin/laptop-powerctl policy apply --source auto' "$INIT2"
grep -qF 'RUN+="/opt/lpctl/bin/laptop-powerctl-helper usb-autosuspend-device %k"' "$UDEV2"
grep -qF '/opt/lpctl/lib/systemd/system/laptop-powerctl-boot.service' "$MAN2"
for generated in "$UNIT2" "$INIT2" "$UDEV2" "$MAN2"; do
    ! grep -qF '/usr/local' "$generated"
done
! grep -q '@' "$MAN2"
grep -qE '^\.TH LAPTOP-POWERCTL 1 "[0-9]+-[0-9]+-[0-9]+" "laptop-powerctl [0-9]+\.[0-9]+\.[0-9]+"' \
    "$MAN2"
MANIFEST="$BUILD_DIR/install_manifest.txt"
for expected in \
    '/opt/lpctl/share/man/man1/laptop-powerctl.1' \
    '/etc/init.d/laptop-powerctl-boot' \
    '/opt/lpctl/lib/systemd/system/laptop-powerctl-boot.service' \
    '/opt/lpctl/lib/udev/rules.d/90-laptop-powerctl-usb.rules'; do
    grep -qxF "$expected" "$MANIFEST"
done
! grep -q '^/usr/local' "$MANIFEST"
check_foreign "$STAGE2"

REAL_RM=$(command -v rm)
RM_LOG="$WRAP/rm.log"
cat > "$WRAP/rm" <<EOF
#!/bin/sh
for arg in "\$@"; do
    case "\$arg" in
        -*) ;;
        *) printf '%s\n' "\$arg" >> "$RM_LOG" ;;
    esac
done
exec "$REAL_RM" "\$@"
EOF
chmod +x "$WRAP/rm"
RM_LOG=$RM_LOG PATH="$WRAP:$PATH" sh "$SRC_DIR/install.sh" --uninstall \
    --destdir "$STAGE2" --build-dir "$BUILD_DIR" >/dev/null
if [ -f "$RM_LOG" ]; then
    while IFS= read -r removed; do
        case "$removed" in
            "$STAGE2"/*) ;;
            *)
                echo "uninstall removed a path outside $STAGE2: $removed" >&2
                exit 1
                ;;
        esac
    done < "$RM_LOG"
fi
test ! -e "$STAGE2/opt/lpctl/bin/laptop-powerctl"
test ! -e "$STAGE2/opt/lpctl/bin/laptop-powerctl-helper"
test ! -e "$STAGE2/opt/lpctl/bin/lpctl"
test ! -e "$UNIT2"
test ! -e "$UDEV2"
test ! -e "$INIT2"
test ! -e "$MAN2"
test ! -e "$STAGE2/opt/lpctl/share/zsh/site-functions/_laptop-powerctl"
test ! -e "$STAGE2/opt/lpctl/share/bash-completion/completions/laptop-powerctl"
test ! -e "$STAGE2/opt/lpctl/share/bash-completion/completions/lpctl"
test ! -e "$STAGE2/opt/lpctl/share/fish/vendor_completions.d/laptop-powerctl.fish"
test -f "$STAGE2/etc/laptop-powerctl.conf"
grep -qxF keep "$STAGE2/opt/lpctl/share/laptop-powerctl/examples/foreign.sh"
check_foreign "$STAGE2"
if [ "$OUTSIDE_PREFIX_EXISTED" -eq 0 ]; then
    test ! -e "$OUTSIDE_PREFIX"
fi

mkdir -p "$STAGE3/usr/share/man/man1"
printf 'foreign\n' > "$STAGE3/usr/share/man/man1/foreign.1"
printf 'foreign\n' > "$STAGE3/usr/share/laptop-powerctl-foreign"
sh "$SRC_DIR/install.sh" --destdir "$STAGE3" --prefix /usr \
    --build-dir "$BUILD_DIR" >/dev/null
test -x "$STAGE3/usr/bin/laptop-powerctl"
test -x "$STAGE3/usr/bin/laptop-powerctl-helper"
test -L "$STAGE3/usr/bin/lpctl"
UNIT3="$STAGE3/usr/lib/systemd/system/laptop-powerctl-boot.service"
UDEV3="$STAGE3/usr/lib/udev/rules.d/90-laptop-powerctl-usb.rules"
INIT3="$STAGE3/etc/init.d/laptop-powerctl-boot"
MAN3="$STAGE3/usr/share/man/man1/laptop-powerctl.1"
test -f "$UNIT3"
test -f "$UDEV3"
test -x "$INIT3"
test -f "$MAN3"
grep -qF 'ExecStart=/usr/bin/laptop-powerctl policy apply --source auto' "$UNIT3"
grep -qF '/usr/bin/laptop-powerctl policy apply --source auto' "$INIT3"
grep -qF 'RUN+="/usr/bin/laptop-powerctl-helper usb-autosuspend-device %k"' "$UDEV3"
grep -qF '/usr/lib/systemd/system/laptop-powerctl-boot.service' "$MAN3"
for generated in "$UNIT3" "$INIT3" "$UDEV3" "$MAN3"; do
    ! grep -qF '/usr/local' "$generated"
done
test -f "$STAGE3/usr/share/man/man1/foreign.1"
test -f "$STAGE3/usr/share/laptop-powerctl-foreign"
sh "$SRC_DIR/install.sh" --uninstall --destdir "$STAGE3" --prefix /usr \
    --build-dir "$BUILD_DIR" >/dev/null
test ! -e "$STAGE3/usr/bin/laptop-powerctl"
test ! -e "$STAGE3/usr/bin/laptop-powerctl-helper"
test ! -e "$STAGE3/usr/bin/lpctl"
test ! -e "$UNIT3"
test ! -e "$UDEV3"
test ! -e "$INIT3"
test ! -e "$MAN3"
test -f "$STAGE3/etc/laptop-powerctl.conf"
test -f "$STAGE3/usr/share/man/man1/foreign.1"
test -f "$STAGE3/usr/share/laptop-powerctl-foreign"

CUSTOM_BUILD="$TAMPER/custom-build"
mkdir -p "$CUSTOM_BUILD"
cat > "$CUSTOM_BUILD/CMakeCache.txt" <<'EOF'
CMAKE_INSTALL_BINDIR:PATH=bin
CMAKE_INSTALL_MANDIR:PATH=share/man
CMAKE_INSTALL_DATADIR:PATH=share
LAPTOP_POWERCTL_SYSCONFDIR:PATH=/etc/custom
EOF
cat > "$CUSTOM_BUILD/install_manifest.txt" <<'EOF'
/opt/custom/bin/laptop-powerctl
/opt/custom/bin/laptop-powerctl-helper
/opt/custom/share/man/man1/laptop-powerctl.1
/opt/custom/lib/systemd/system/laptop-powerctl-boot.service
/etc/custom/init.d/laptop-powerctl-boot
/etc/custom/laptop-powerctl.conf
EOF
for path in \
    opt/custom/bin/laptop-powerctl \
    opt/custom/bin/laptop-powerctl-helper \
    opt/custom/share/man/man1/laptop-powerctl.1 \
    opt/custom/lib/systemd/system/laptop-powerctl-boot.service \
    etc/custom/init.d/laptop-powerctl-boot \
    etc/custom/laptop-powerctl.conf; do
    mkdir -p "$STAGE4/$(dirname "$path")"
    printf 'installed\n' > "$STAGE4/$path"
done
sh "$SRC_DIR/install.sh" --uninstall --destdir "$STAGE4" --prefix /opt/custom \
    --build-dir "$CUSTOM_BUILD" >/dev/null
test ! -e "$STAGE4/opt/custom/bin/laptop-powerctl"
test ! -e "$STAGE4/opt/custom/bin/laptop-powerctl-helper"
test ! -e "$STAGE4/opt/custom/share/man/man1/laptop-powerctl.1"
test ! -e "$STAGE4/opt/custom/lib/systemd/system/laptop-powerctl-boot.service"
test ! -e "$STAGE4/etc/custom/init.d/laptop-powerctl-boot"
test -f "$STAGE4/etc/custom/laptop-powerctl.conf"
sh "$SRC_DIR/install.sh" --uninstall --purge --destdir "$STAGE4" --prefix /opt/custom \
    --build-dir "$CUSTOM_BUILD" >/dev/null
test ! -e "$STAGE4/etc/custom/laptop-powerctl.conf"

tamper_case() {
    name=$1
    line=$2
    root="$TAMPER/$name"
    mkdir -p "$root/build" "$root/stage/opt/custom/bin" "$root/outside" \
        "$root/stage/etc" "$root/stage/etc/custom"
    printf 'keep\n' > "$root/outside/target"
    printf 'keep\n' > "$root/stage/etc/passwd"
    printf 'keep\n' > "$root/stage/etc/custom/laptop-powerctl.conf"
    printf 'keep\n' > "$root/stage/opt/custom/bin/laptop-powerctl"
    cat > "$root/build/CMakeCache.txt" <<'EOF'
CMAKE_INSTALL_BINDIR:PATH=bin
CMAKE_INSTALL_MANDIR:PATH=share/man
CMAKE_INSTALL_DATADIR:PATH=share
LAPTOP_POWERCTL_SYSCONFDIR:PATH=/etc/custom
EOF
    printf '%s\n' "/opt/custom/bin/laptop-powerctl" "$line" > "$root/build/install_manifest.txt"
    if sh "$SRC_DIR/install.sh" --uninstall --destdir "$root/stage" --prefix /opt/custom \
        --build-dir "$root/build" >/dev/null 2>&1; then
        echo "uninstall accepted a tampered manifest containing: $line" >&2
        exit 1
    fi
    test -f "$root/outside/target"
    test -f "$root/stage/etc/passwd"
    test -f "$root/stage/etc/custom/laptop-powerctl.conf"
    test -f "$root/stage/opt/custom/bin/laptop-powerctl"
}

tamper_case traversal '../outside/target'
tamper_case traversal_abs '/opt/custom/../escape'
tamper_case relative 'relative/file'
tamper_case weird '-rf'
tamper_case outside_prefix '/etc/custom/other.conf'
tamper_case arbitrary_prefix '/opt/custom/share/laptop-powerctl/examples/foreign.sh'
tamper_case arbitrary_conf '/etc/custom/evil.conf'
tamper_case arbitrary_init '/etc/custom/init.d/evil'
tamper_case passwd '/etc/passwd'
tamper_case triple_slash '/opt/custom///share/laptop-powerctl/examples/display-niri.sh'
tamper_case empty ''

arbitrary_pair() {
    name=$1
    conf=$2
    init=$3
    root="$TAMPER/$name"
    mkdir -p "$root/build" "$root/stage/opt/custom/bin" "$root/stage/etc/evil/init.d"
    printf 'keep\n' > "$root/stage/opt/custom/bin/laptop-powerctl"
    printf 'keep\n' > "$root/stage/etc/evil/laptop-powerctl.conf"
    printf 'keep\n' > "$root/stage/etc/evil/init.d/laptop-powerctl-boot"
    cat > "$root/build/CMakeCache.txt" <<'EOF'
CMAKE_INSTALL_BINDIR:PATH=bin
CMAKE_INSTALL_MANDIR:PATH=share/man
CMAKE_INSTALL_DATADIR:PATH=share
LAPTOP_POWERCTL_SYSCONFDIR:PATH=/etc/custom
EOF
    printf '%s\n' "/opt/custom/bin/laptop-powerctl" "$conf" "$init" \
        > "$root/build/install_manifest.txt"
    if sh "$SRC_DIR/install.sh" --uninstall --destdir "$root/stage" --prefix /opt/custom \
        --build-dir "$root/build" >/dev/null 2>&1; then
        echo "uninstall accepted an arbitrary config and init pair" >&2
        exit 1
    fi
    test -f "$root/stage/etc/evil/laptop-powerctl.conf"
    test -f "$root/stage/etc/evil/init.d/laptop-powerctl-boot"
    test -f "$root/stage/opt/custom/bin/laptop-powerctl"
}

arbitrary_pair arbitrary_pair '/etc/evil/laptop-powerctl.conf' \
    '/etc/evil/init.d/laptop-powerctl-boot'

prefix_tamper() {
    name=$1
    root_line=$2
    extra=${3:-}
    root="$TAMPER/$name"
    mkdir -p "$root/build" "$root/stage/etc/bin" "$root/stage/etc"
    printf 'keep\n' > "$root/stage/etc/passwd"
    printf 'keep\n' > "$root/stage/etc/bin/laptop-powerctl"
    printf '%s\n' "$root_line" > "$root/build/install_manifest.txt"
    if [ -n "$extra" ]; then
        printf '%s\n' "$extra" >> "$root/build/install_manifest.txt"
        mkdir -p "$root/stage/$(dirname "$extra")"
        printf 'keep\n' > "$root/stage$extra"
    fi
    if sh "$SRC_DIR/install.sh" --uninstall --destdir "$root/stage" --prefix /usr/local \
        --build-dir "$root/build" >/dev/null 2>&1; then
        echo "uninstall accepted a bad manifest prefix: $root_line" >&2
        exit 1
    fi
    test -f "$root/stage/etc/passwd"
    test -f "$root/stage/etc/bin/laptop-powerctl"
    if [ -n "$extra" ]; then
        test -f "$root/stage$extra"
    fi
}

prefix_tamper prefix_bin '/bin/laptop-powerctl'
prefix_tamper prefix_double '//bin/laptop-powerctl'
prefix_tamper prefix_triple '///bin/laptop-powerctl'
prefix_tamper prefix_etc '/etc/bin/laptop-powerctl' '/etc/passwd'
