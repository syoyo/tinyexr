#!/usr/bin/env python3
# Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
# SPDX-License-Identifier: BSD-3-Clause
"""Check that strict Safe C and plain-C objects of one library agree on ABI.

Safe C passes and stores a __bidi_indexable pointer as three words; every
other compiler ignores the annotation and uses one. Nothing reports the
difference when a strict file and a plain-C trust file share such a struct
field, parameter or result: the `safe_c types` pragma (and the hand-written
type-identity shims) turn the compiler's own link check off. So:

  1. every record seen by both sides must have the same size and field
     offsets in the strict and the plain compile;
  2. no function declared in a header may use __bidi_indexable, except
     static ones. Use __counted_by(n) with n a parameter instead.

usage: safec_abi_check.py --name LIB --strict-cc CC --plain-cc CC
           --strict "files" --plain "files" --headers "files" -- cflags...
"""
import argparse
import concurrent.futures
import os
import re
import subprocess
import sys


def layouts(cc, cflags, path):
    """{record name: (size, [(offset, field), ...])} for one file."""
    r = subprocess.run(
        [cc, *cflags, "-w", "-fsyntax-only", "-Xclang",
         "-fdump-record-layouts-complete", path],
        capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"{cc} failed on {path}:\n{r.stderr[-2000:]}")
    out = {}
    for block in r.stdout.split("*** Dumping AST Record Layout")[1:]:
        fields, name, size = [], None, None
        for line in block.splitlines():
            z = re.search(r"\[sizeof=(\d+)", line)
            if z:
                size = int(z[1])
                break
            m = re.match(r"\s*([\d:-]+) \|\s+(\S.*)$", line)
            if not m:
                continue
            if name is None:
                name = m[2].strip()
            else:
                fields.append((m[1], m[2].split()[-1]))
        if name and size is not None:
            out[name] = (size, fields)
    return out


def merge(cc, cflags, files, pool):
    seen = {}
    for d in pool.map(lambda f: layouts(cc, cflags, f), files):
        seen.update(d)
    return seen


def bidi_prototypes(path):
    def blank(m):
        return "\n" * m[0].count("\n")

    with open(path, errors="replace") as f:
        s = f.read()
    s = re.sub(r"/\*.*?\*/", blank, s, flags=re.S)
    s = re.sub(r"//[^\n]*", "", s)
    s = re.sub(r"^[ \t]*#(?:[^\n]*\\\n)*[^\n]*", blank, s, flags=re.M)
    for m in re.finditer(r"[^;{}]*?\b(\w+)\s*\([^;{}]*\)\s*;", s):
        if "__bidi_indexable" in m[0] and not re.search(r"\bstatic\b", m[0]):
            yield s.count("\n", 0, m.start(1)) + 1, m[1]


def main():
    ap = argparse.ArgumentParser()
    for o in ("name", "strict-cc", "plain-cc", "strict", "plain", "headers"):
        ap.add_argument("--" + o, required=True)
    ap.add_argument("cflags", nargs="*")
    a = ap.parse_args()
    bad = 0
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        strict = merge(a.strict_cc, a.cflags, a.strict.split(), pool)
        plain = merge(a.plain_cc, a.cflags, a.plain.split(), pool)
    common = sorted(strict.keys() & plain.keys())
    if not common:
        sys.exit(f"{a.name}: no shared records found (wrong file lists?)")
    for n in common:
        (ss, sf), (ps, pf) = strict[n], plain[n]
        if ss != ps or sf != pf:
            bad += 1
            at = next((x[1] for x, y in zip(sf, pf) if x != y), "?")
            print(f"{a.name}: {n}: {ss} bytes strict, {ps} plain "
                  f"(first moved field: {at})")
    for h in a.headers.split():
        for line, fn in bidi_prototypes(h):
            bad += 1
            print(f"{h}:{line}: {fn}: __bidi_indexable in a shared prototype")
    if bad:
        sys.exit(f"{a.name} safe-c ABI check: {bad} mismatch(es)")
    print(f"{a.name} safe-c ABI check: OK ({len(common)} shared records)")


if __name__ == "__main__":
    main()
