#!/usr/bin/env python3
"""Verify that a companion shared library exports only symbols matching a given prefix."""

import re
import subprocess
import sys


def strip_version(sym: str) -> str:
    return sym.split("@", 1)[0]


def main() -> int:
    if len(sys.argv) != 3:
        print(f"usage: {sys.argv[0]} <path/to/lib.so> <prefix>", file=sys.stderr)
        return 2

    lib_path, prefix = sys.argv[1], sys.argv[2]
    pattern = re.compile(rf"^{re.escape(prefix)}")

    def_out = subprocess.check_output(["nm", "-D", "--defined-only", lib_path], text=True)
    bad = []
    good = []
    for line in def_out.splitlines():
        parts = line.strip().split()
        if len(parts) < 3:
            continue
        sym_type = parts[1]
        sym = strip_version(parts[2])
        if sym_type not in ("T", "D", "R", "B"):
            continue
        if sym in ("_init", "_fini", "__bss_start", "_edata", "_end"):
            continue
        if pattern.match(sym):
            good.append(sym)
        else:
            bad.append(sym)

    if bad:
        print(f"FAIL: non-{prefix}* exported symbols in {lib_path}: {bad}", file=sys.stderr)
        return 1
    if not good:
        print(f"FAIL: expected {prefix}* exports in {lib_path}, found none", file=sys.stderr)
        return 1

    print(f"[PASS] symbol prefix check passed ({len(good)} {prefix}* exports).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
