#!/bin/sh
# The logger's poller (firmware/leaf_poll.h + leaf_log.h) on a PC. Arguments: recorded files of one power-on to
# replay (optional, see test_poll.cpp).
set -e
cd "$(dirname "$0")"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
# the poller's own part of leaf_log.h, without the ESP32's CAN driver
sed -n '/^\/\/ -*  *diagnostic poller/,/^static void can_task_/p' ../firmware/leaf_log.h |
  sed -e '$d' -e '/^static void twai_mode_/,/^}/d' > "$T/poller_part.inc"
g++ -std=gnu++20 -O2 -Wall -Wno-unused -I../firmware -I"$T" test_poll.cpp -o "$T/t"
"$T/t" "$@"
