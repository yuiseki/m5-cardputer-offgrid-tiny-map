#!/usr/bin/env bash
# Turns a MapLibre style into the small table the Cardputer reads. Needs g++.
#
#   tools/make-style.sh STYLE.json dark.tms      then copy dark.tms to /styles on the card
set -eu
[ "$#" = 2 ] || { echo "usage: tools/make-style.sh STYLE.json OUT.tms" >&2; exit 2; }
here="$(cd "$(dirname "$0")/.." && pwd)"
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
g++ -std=c++17 -O1 -o "$out/make-style" "$here"/tools/style/*.cpp
"$out/make-style" "$1" "$2"
