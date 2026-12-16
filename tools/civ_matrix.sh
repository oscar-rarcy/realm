#!/bin/bash
# (REALM_BIN=path runs another binary, so you can keep building meanwhile.)
# Civ balance: every ordered civ pair duels on seeds 1..N with both seats
# running the same AI temperament, so seat/spawn/persona luck cancels.
#   tools/civ_matrix.sh <outdir> [seeds=10] [persona=2] && python3 tools/civ_matrix.py <outdir>
set -e
out=${1:?usage: tools/civ_matrix.sh <outdir> [seeds] [persona]}; n=${2:-10}; pers=${3:-2}
mkdir -p "$out"; cd "$(dirname "$0")/.."
for a in 0 1 2 3; do for b in 0 1 2 3; do [ $a = $b ] && continue
  for s in $(seq 1 "$n"); do echo "$a $b $s"; done; done; done |
REALM_VERIFY_ALLAI=1 REALM_VERIFY_PERSONAS=$pers,$pers xargs -P "$(sysctl -n hw.ncpu 2>/dev/null || nproc)" -n 3 sh -c \
  'REALM_VERIFY_CIVS=$0,$1 ${REALM_BIN:-./realm} --verify "$2" 36000 1 -1 -1 > "'"$out"'/c$0-$1-s$2.txt"'
