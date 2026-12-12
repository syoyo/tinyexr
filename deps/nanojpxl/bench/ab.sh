#!/bin/sh
# Compare two bench binaries fairly on a busy machine: run them alternately and
# keep, per row, the lowest instructions and cycles per pixel of each.
#
#   bench/ab.sh rounds A B -- bench-arguments...
#
# Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
# SPDX-License-Identifier: BSD-3-Clause
rounds=$1; a=$2; b=$3; shift 4
tmp=$(mktemp -d) || exit 1
trap 'rm -rf "$tmp"' EXIT
i=0
while [ "$i" -lt "$rounds" ]; do
    "$a" "$@" >>"$tmp/a" || exit 1
    "$b" "$@" >>"$tmp/b" || exit 1
    i=$((i + 1))
done
for f in a b; do
    awk '/ins\/px/ && /nanojpxl/ {
        key = $1 " " $2
        for (k = 1; k <= NF; k++) {
            if ($k == "ins/px") ins = $(k - 1)
            if ($k == "cyc/px") cyc = $(k - 1)
        }
        if (!(key in c)) { order[++n] = key; c[key] = cyc; s[key] = ins }
        if (cyc + 0 < c[key] + 0) c[key] = cyc
        if (ins + 0 < s[key] + 0) s[key] = ins
    } END { for (k = 1; k <= n; k++) print order[k], s[order[k]], c[order[k]] }' \
        "$tmp/$f" >"$tmp/$f.min"
done
printf '%-22s %10s %10s %7s %10s %10s %7s\n' case 'A ins/px' 'B ins/px' B/A \
    'A cyc/px' 'B cyc/px' B/A
paste -d' ' "$tmp/a.min" "$tmp/b.min" | awk '{
    printf "%-22s %10.1f %10.1f %7.2f %10.1f %10.1f %7.2f\n",
        $1 " " $2, $3, $7, $7 / $3, $4, $8, $8 / $4 }'
