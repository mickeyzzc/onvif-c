#!/bin/sh
# Footprint regression gate (issue #31).
#
# onvif-c is performance-first: the optional services are compiled in only
# when asked for. This gate measures the flash footprint of the library
# objects (.text + .rodata + .data, host stubs, -Os) in two configurations:
#
#   full     every feature enabled (the default surface)
#   minimal  ONVIF_C_ENABLE_* all 0
#
# and fails when
#   - full or minimal grows more than SIZE_TOLERANCE_PCT over the recorded
#     baseline (unexpected growth), or
#   - minimal is more than SIZE_MINIMAL_MAX_PCT of full (on-demand loading
#     stopped paying off).
#
# Usage: tools/check_size.sh            (CC=cc)
#        CC=clang tools/check_size.sh   (ratio only: baselines are gcc)
#
# Update tools/size_baseline.txt in the same commit as an intended size
# change, with the new numbers from a run of this script.
set -e
cd "$(dirname "$0")/.."

CC="${CC:-cc}"
TOLERANCE="${SIZE_TOLERANCE_PCT:-5}"
MINIMAL_MAX="${SIZE_MINIMAL_MAX_PCT:-65}"
CFLAGS="-std=c99 -Os -D_DEFAULT_SOURCE"
BASELINE="tools/size_baseline.txt"
TMP="${TMPDIR:-/tmp}/onvif_c_size"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT

BASE_SRCS="core/onvif_xml.c core/onvif_time.c esp_idf/onvif_c_service.c"
EVENT_SRCS="core/onvif_events_ring.c esp_idf/onvif_c_events.c"
WSSE_SRCS="core/onvif_wsse.c"
DISCOVERY_SRCS="core/onvif_probe.c esp_idf/onvif_c_discovery.c"

measure() {
    rm -f "$TMP"/*.o
    for src in "$@"; do
        # shellcheck disable=SC2086
        $CC $CFLAGS -Itests/host_stubs -c "$src" -o "$TMP/$(basename "$src").o"
    done
    # shellcheck disable=SC2086
    size -A "$TMP"/*.o |
        awk '$1==".text"||$1==".rodata"||$1==".data"{s+=$2} END{print s+0}'
}

FULL=$(measure $BASE_SRCS $EVENT_SRCS $WSSE_SRCS $DISCOVERY_SRCS)
MINIMAL=$(measure $BASE_SRCS)

baseline() {
    awk -v key="$1" '$1==key{print $2}' "$BASELINE"
}

CC_ID=$($CC --version 2>/dev/null | head -1)
echo "size gate: $CC_ID"
printf '  full    %6s bytes\n' "$FULL"
printf '  minimal %6s bytes\n' "$MINIMAL"

if ! $CC --version 2>/dev/null | grep -q "Free Software Foundation"; then
    echo "  note: no gcc baseline for this compiler; enforcing the ratio only"
else
    for config in full minimal; do
        eval "actual=\$$(echo "$config" | tr '[:lower:]' '[:upper:]')"
        base=$(baseline "$config")
        [ -n "$base" ] || {
            echo "size gate: no '$config' baseline in $BASELINE" >&2
            exit 1
        }
        limit=$((base + base * TOLERANCE / 100))
        if [ "$actual" -gt "$limit" ]; then
            echo "size gate: $config is $actual bytes, over ${limit} (baseline" \
                "$base + ${TOLERANCE}%)" >&2
            exit 1
        fi
        if [ "$actual" -lt $((base - base * TOLERANCE / 100)) ]; then
            echo "  note: $config shrank to $actual; update $BASELINE" \
                "(baseline $base)" >&2
        fi
    done
fi

RATIO=$((MINIMAL * 100 / FULL))
echo "  minimal/full: ${RATIO}% (limit ${MINIMAL_MAX}%)"
if [ "$RATIO" -gt "$MINIMAL_MAX" ]; then
    echo "size gate: on-demand loading saves too little (${RATIO}% >" \
        "${MINIMAL_MAX}%)" >&2
    exit 1
fi

echo "size gate OK"
