#!/bin/sh
# onvif-c host tests — zero dependencies beyond a C compiler + pthreads.
#
#   tests/run.sh                              build & run both suites
#   CC=clang tests/run.sh                     alternate compiler
#   EXTRA_CFLAGS="-fsanitize=address,undefined" tests/run.sh   opt-in sanitizers
#
# Suite 1: core goldens (pure C, no stubs) — pins the byte-stability contract.
# Suite 2: port layer — the real esp_idf/ handlers driven through the
#          ESP-IDF stubs in tests/host_stubs/ (fake httpd, fake clock via
#          -Wl,--wrap=time, pthread tasks, virtual UDP network).
set -e
cd "$(dirname "$0")"
CC="${CC:-cc}"
CFLAGS="-std=c99 -Wall -Wextra -Werror -O1 -g -D_DEFAULT_SOURCE ${EXTRA_CFLAGS:-}"

CORE_SRCS="../core/onvif_xml.c ../core/onvif_time.c ../core/onvif_wsse.c ../core/onvif_probe.c ../core/onvif_events_ring.c"
PORT_SRCS="../esp_idf/onvif_c_service.c ../esp_idf/onvif_c_events.c ../esp_idf/onvif_c_discovery.c"

# docs freshness: the Status line in both READMEs must name the version
# encoded in ONVIF_C_VERSION (major*10000 + minor*100 + patch).
readme_version() {
    awk '/^## (Status|状态)/{f=1;next} f&&/^v[0-9]+\.[0-9]+\.[0-9]+/{match($0,/^v[0-9]+\.[0-9]+\.[0-9]+/);print substr($0,RSTART,RLENGTH);exit}' "$1"
}
VERSION_NUM=$(sed -n 's/^#define ONVIF_C_VERSION \([0-9]*\)$/\1/p' ../include/onvif_c.h)
[ -n "$VERSION_NUM" ] || { echo "docs freshness: ONVIF_C_VERSION not found"; exit 1; }
EXPECTED="v$((VERSION_NUM / 10000)).$(((VERSION_NUM / 100) % 100)).$((VERSION_NUM % 100))"
for readme in ../README.md ../README.zh-CN.md; do
    ACTUAL=$(readme_version "$readme")
    [ "$ACTUAL" = "$EXPECTED" ] || {
        echo "docs freshness: $readme Status is '$ACTUAL', ONVIF_C_VERSION says '$EXPECTED'"
        exit 1
    }
done
echo "docs freshness OK ($EXPECTED)"

echo "== feature matrix (all optional features compiled out) =="
for src in $CORE_SRCS $PORT_SRCS; do
    $CC $CFLAGS -Ihost_stubs \
        -DONVIF_C_ENABLE_EVENTS=0 -DONVIF_C_ENABLE_WSSE=0 \
        -DONVIF_C_ENABLE_MEDIA2=0 -DONVIF_C_ENABLE_DISCOVERY=0 \
        -c "$src" -o "/tmp/onvif_c_min_$(basename "$src" .c).o"
done
echo "feature matrix OK"

echo "== core goldens =="
$CC $CFLAGS -o /tmp/onvif_c_core test_core.c $CORE_SRCS
/tmp/onvif_c_core

echo "== conformance vectors =="
python3 ../tools/gen_conformance.py

echo "== port layer (ESP-IDF stubs) =="
$CC $CFLAGS -Ihost_stubs -pthread -Wl,--wrap=time \
    -o /tmp/onvif_c_port \
    test_port_main.c test_service.c test_events.c test_discovery.c test_conformance.c \
    host_stubs/onvif_fake.c \
    $CORE_SRCS $PORT_SRCS
/tmp/onvif_c_port

echo "host tests OK"
