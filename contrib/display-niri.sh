#!/bin/sh
# Example power hook for niri: set the refresh rate and VRR of the first
# connected output. Keeps the current resolution, changes only the refresh.
#
#   display-niri.sh 60 off
#   display-niri.sh 165 on
#
# Requires: niri, jq, and a live NIRI_SOCKET in the environment.

set -eu

hz=${1:?usage: display-niri.sh <refresh-hz> <vrr on|off|keep> [--dry-run]}
vrr=${2:-keep}
dry_run=${3:-}

case "$vrr" in
    on|off|keep) ;;
    *)
        echo "display-niri.sh: vrr must be on, off or keep" >&2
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
     | if . == null then empty else "\(.width)x\(.height)@\(.refresh_rate)" end')

[ -n "$mode" ] || {
    echo "display-niri.sh: ${width}x${height} has no mode near ${hz} Hz" >&2
    exit 1
}

if [ "$dry_run" = "--dry-run" ]; then
    echo "would run: niri msg output $name mode $mode"
    [ "$vrr" = keep ] || echo "would run: niri msg output $name vrr $vrr"
    exit 0
fi

niri msg output "$name" mode "$mode"
[ "$vrr" = keep ] || niri msg output "$name" vrr "$vrr"
