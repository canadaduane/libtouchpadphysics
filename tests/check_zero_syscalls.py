#!/usr/bin/env python3
"""Verify that libtouchpadphysics.so has zero OS syscall imports and exports only tpp_* symbols."""

import re
import subprocess
import sys

ALLOWED_UNDEFINED = {
    # Standard C11 allocator & memory intrinsics
    "calloc",
    "malloc",
    "realloc",
    "free",
    "memset",
    "memcpy",
    "memmove",
    # Standard C11 libm math routines
    "atan2",
    "exp",
    "fmax",
    "fmin",
    "hypot",
    "pow",
    "round",
    "sqrt",
    "trunc",
    # ELF / compiler / glibc runtime glue
    "__cxa_finalize",
    "__gmon_start__",
    "__stack_chk_fail",
    "_ITM_deregisterTMCloneTable",
    "_ITM_registerTMCloneTable",
}


def strip_version(sym: str) -> str:
    return sym.split("@", 1)[0]


def main() -> int:
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} <path/to/libtouchpadphysics.so>", file=sys.stderr)
        return 2

    lib_path = sys.argv[1]

    # 1. Inspect dynamic undefined symbols (imports); -D works on both stripped and unstripped .so files.
    undef_out = subprocess.check_output(["nm", "-D", "-u", lib_path], text=True)
    unexpected = []
    for line in undef_out.splitlines():
        parts = line.strip().split()
        if not parts:
            continue
        sym = strip_version(parts[-1])
        if sym not in ALLOWED_UNDEFINED:
            unexpected.append(sym)

    if unexpected:
        print(f"FAIL: unexpected undefined symbols in {lib_path}: {unexpected}", file=sys.stderr)
        return 1

    # 2. Inspect exported dynamic symbols (must all start with tpp_).
    def_out = subprocess.check_output(["nm", "-D", "--defined-only", lib_path], text=True)
    bad_exports = []
    tpp_exports = []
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
        if re.match(r"^tpp_", sym):
            tpp_exports.append(sym)
        else:
            bad_exports.append(sym)

    if bad_exports:
        print(f"FAIL: non-tpp_ exported symbols in {lib_path}: {bad_exports}", file=sys.stderr)
        return 1

    if len(tpp_exports) < 10:
        print(f"FAIL: expected public tpp_* exports, found only {tpp_exports}", file=sys.stderr)
        return 1

    print(f"[PASS] zero-syscall check passed ({len(tpp_exports)} tpp_* exports, zero OS syscalls).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
