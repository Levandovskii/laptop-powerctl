#!/bin/sh
# Example hook for niri: set the refresh rate and VRR of the first connected
# output. The power event comes from LAPTOP_POWERCTL_EVENT.
#
#   LAPTOP_POWERCTL_EVENT=ac display-niri.sh
#   LAPTOP_POWERCTL_EVENT=battery display-niri.sh --dry-run
#
# Requires: niri, jq, and a live NIRI_SOCKET in the environment.

set -eu

dry_run=0
case "${1:-}" in
    --dry-run) dry_run=1 ;;
    "") ;;
    *)
        echo "usage: display-niri.sh [--dry-run]" >&2
        exit 2
        ;;
esac

case "${LAPTOP_POWERCTL_EVENT:-}" in
    ac)
        hz=165
        vrr=on
        ;;
    battery)
        hz=60
        vrr=off
        ;;
    *)
        echo "display-niri.sh: LAPTOP_POWERCTL_EVENT must be ac or battery" >&2
        exit 2
        ;;
esac

json=$(niri msg --json outputs)
name=$(printf '%s' "$json" | jq -r 'keys[0] // empty')
[ -n "$name" ] || {
    echo "display-niri.sh: no connected output" >&2
    exit 1
}

read -r width height <<EOF
$(printf '%s' "$json" | jq -r --arg n "$name" '.[$n].modes[.[$n].current_mode] | "\(.width) \(.height)"')
EOF

mode=$(printf '%s' "$json" | jq -r \
    --arg n "$name" \
    --argjson w "$width" \
    --argjson h "$height" \
    --argjson hz "$hz" \
    '.[$n].modes
     | map(select(.width == $w and .height == $h))
     | map(select((.refresh_rate / 1000 | round) == $hz))
     | first
     | if . == null then empty else "\(.width)x\(.height)@\(.refresh_rate / 1000)" end')

[ -n "$mode" ] || {
    echo "display-niri.sh: ${width}x${height} has no mode near ${hz} Hz" >&2
    exit 1
}

if [ "$dry_run" -eq 1 ]; then
    echo "would run: niri msg output $name mode $mode"
    echo "would run: niri msg output $name vrr $vrr"
    exit 0
fi

niri msg output "$name" mode "$mode"
niri msg output "$name" vrr "$vrr"
