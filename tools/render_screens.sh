#!/bin/sh
# Pictures of every screen page from a recorded drive: render_screens.sh DRIVE.txt OUTDIR SECOND...
# DRIVE.txt: one line a second, see render_screens.cpp. Same drawing code as the logger.
set -e
T=$(mktemp -d); HERE=$(dirname "$0")
g++ -O2 -Wall -Wno-unused-function -I"$HERE/../firmware" "$HERE/render_screens.cpp" -o "$T/r"
D=$1; shift; mkdir -p "$1"; "$T/r" "$@" < "$D"; rm -rf "$T"
