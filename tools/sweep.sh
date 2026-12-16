#!/bin/bash
# Balance sweep: 24 duels, 24 four-player and 8 eight-player all-AI matches
# (random climate + layout, Normal, 3 game-years), run in parallel.
#   tools/sweep.sh <outdir> && python3 tools/sweep_analyze.py <outdir>
set -e
out=${1:?usage: tools/sweep.sh <outdir> [ticks] [layout]}; ticks=${2:-36000}; lay=${3:--1}
mkdir -p "$out"
cd "$(dirname "$0")/.."
jobs() {
  for s in $(seq 1 24); do echo "1 $s"; echo "3 $s"; done
  for s in $(seq 1 8); do echo "7 $s"; done
}
jobs | REALM_VERIFY_ALLAI=1 xargs -P "$(sysctl -n hw.ncpu 2>/dev/null || nproc)" -n 2 sh -c \
  '${REALM_BIN:-./realm} --verify "$1" '"$ticks"' "$0" -1 '"$lay"' > "'"$out"'/a$0-s$1.txt"'
