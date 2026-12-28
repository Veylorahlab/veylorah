#!/usr/bin/env python3
# Copyright (c) 2026, The Veylorah Project
#
# Annotated machine-code listing of the functions a blinding getter runs on its secret, from
# a program linked against the release library (tools/ct-valgrind builds one, ctime_test,
# without position independence).
#
# usage: annotate.py [--full] PROGRAM GETTER [MEMCHECK_LOG ...]
#
# Without --full only the tagged instructions are printed (with each function's size), and
# the full text only of functions of at most 100 instructions.
#
# Starting at the exported GETTER, follows direct calls and calls through the GOT, and lists
# every function reached except those in SKIP (allocation, copying, panics and formatting,
# and the decoding of the record's four public points). In each listed function, every
#   conditional jump              JCC
#   indirect call or jump         IND
#   memory operand with an index  MEM  (base+index*scale: an address computed from data)
#   cmov / setcc / sbb / adc      MASK (branch-free selection or carry)
# is tagged. A memcheck log of the same program run on the same getter with secret inputs
# (tools/ct-valgrind) marks the sites memcheck found to depend on the secret: SECRET. A site
# without that mark was reached with secret inputs and found not to depend on them, or was
# not reached at all; the listing says which, from the log.
#
# Crate names that carry an upstream project's name are shortened (fcmp_pp::).
import re
import struct
import subprocess
import sys

SKIP = re.compile(
    r"^(core::panicking|core::fmt|core::option::(unwrap|expect)_failed|core::result::unwrap_failed|"
    r"alloc::|__rust|<alloc::|core::ptr::drop_in_place|memcpy|memmove|memset|malloc|free|calloc|"
    r"realloc|bcmp|memcmp|std::|<std::|<core::fmt|.*::read_G\b|.*::read_G::|"
    r"<dalek_ff_group::EdwardsPoint as group::GroupEncoding>::from_bytes|"
    r"<curve25519_dalek::edwards::CompressedEdwardsY>::decompress|_Unwind|__stack_chk|.*as core::ops::drop::Drop>::drop|"
    r"core::ptr::drop_glue)")
PANIC = re.compile(r"^(core::panicking::|core::option::(unwrap|expect)_failed|core::result::unwrap_failed)")


def run(*cmd):
    return subprocess.run(cmd, check=True, capture_output=True, text=True).stdout


def short(name):
    return re.sub(r"\b\w*fcmp_plus_plus\b", "fcmp_pp", name)


def main():
    args = sys.argv[1:]
    full = args[:1] == ["--full"]
    if full:
        args = args[1:]
    prog, getter, logs = args[0], args[1], args[2:]
    sections = []
    for line in run("readelf", "-S", "-W", prog).splitlines():
        m = re.match(r"\s*\[\s*\d+\]\s+(\S+)\s+(\S+)\s+([0-9a-f]+)\s+([0-9a-f]+)\s+([0-9a-f]+)", line)
        if m and m.group(2) != "NOBITS":
            sections.append((int(m.group(3), 16), int(m.group(4), 16), int(m.group(5), 16)))
    data = open(prog, "rb").read()

    def read64(addr):
        for va, off, size in sections:
            if va and va <= addr < va + size:
                return struct.unpack_from("<Q", data, off + addr - va)[0]
        return None

    symbols, dyn = {}, {}
    for line in run("nm", "-C", "--defined-only", prog).splitlines():
        p = line.split(" ", 2)
        if len(p) == 3 and p[1] in "tTwW":
            symbols.setdefault(int(p[0], 16), p[2])
    for line in run("objdump", "-R", "-C", prog).splitlines():
        m = re.match(r"([0-9a-f]+)\s+R_X86_64_(GLOB_DAT|JUMP_SLOT)\s+(\S+)", line)
        if m:
            dyn[int(m.group(1), 16)] = m.group(3).split("@")[0]

    funcs, cur = {}, None
    for line in run("objdump", "-d", "-C", "--no-show-raw-insn", prog).splitlines():
        m = re.match(r"^([0-9a-f]+) <(.*)>:$", line)
        if m:
            cur = int(m.group(1), 16)
            funcs[cur] = (m.group(2), [])
            continue
        m = re.match(r"^\s+([0-9a-f]+):\s+(.*)$", line)
        if m and cur is not None:
            funcs[cur][1].append((int(m.group(1), 16), m.group(2).strip()))
    by_name = {v[0]: k for k, v in funcs.items()}

    def target(text):
        m = re.match(r"(call|jmp)\s+([0-9a-f]+) <", text)
        if m:
            return int(m.group(2), 16)
        m = re.search(r"(call|jmp)\s+\*0x[0-9a-f]+\(%rip\)\s+# ([0-9a-f]+)", text)
        if m:
            slot = int(m.group(2), 16)
            if slot in dyn:
                return dyn[slot]
            return read64(slot)
        return None

    def name_of(t):
        if isinstance(t, str):
            return t
        return funcs[t][0] if t in funcs else symbols.get(t, "?")

    # memcheck: sites reported, and whether the getter was run at all
    secret = {}
    for log in logs:
        lines = open(log, errors="replace").read().splitlines()
        for n, line in enumerate(lines):
            if ("Conditional jump or move depends" in line or "Use of uninitialised value" in line) and n + 1 < len(lines):
                m = re.search(r"at 0x([0-9A-F]+):", lines[n + 1])
                if m:
                    secret[int(m.group(1), 16)] = line.split("== ", 1)[-1]

    addr_index = {}
    flat = []
    for k in sorted(funcs):
        for a, t in funcs[k][1]:
            addr_index[a] = len(flat)
            flat.append((a, t))

    def panics_from(a):
        i = addr_index.get(a)
        for _ in range(60):
            if i is None or i >= len(flat):
                return None
            t = flat[i][1]
            if t.startswith("call"):
                n = name_of(target(t)) if target(t) is not None else ""
                return n if PANIC.match(n) else None
            m = re.match(r"jmp\s+([0-9a-f]+)\b", t)
            if m:
                i = addr_index.get(int(m.group(1), 16))
                continue
            if re.match(r"(j\w+|ret|ud2)\b", t):
                return None
            i += 1
        return None

    def jcc_kind(a, text):
        m = re.match(r"j\w+\s+([0-9a-f]+)", text)
        p = panics_from(int(m.group(1), 16)) if m else None
        if p is None:
            i = addr_index.get(a)
            p = panics_from(flat[i + 1][0]) if i is not None and i + 1 < len(flat) else None
        return ("guard: one side calls " + p) if p else None

    start = by_name.get(getter)
    if start is None:
        sys.exit("no function " + getter)
    order, seen, skipped = [], set(), set()
    stack = [start]
    while stack:
        f = stack.pop(0)
        if f in seen or f not in funcs:
            continue
        seen.add(f)
        order.append(f)
        for _, text in funcs[f][1]:
            if text.startswith("call") or text.startswith("jmp"):
                t = target(text)
                if t is None or isinstance(t, str):
                    if isinstance(t, str):
                        skipped.add(t)
                    continue
                if t in funcs and t not in seen:
                    if funcs[t][0] == funcs[f][0]:
                        continue
                    if SKIP.match(funcs[t][0]):
                        skipped.add(funcs[t][0])
                    else:
                        stack.append(t)

    total = {"JCC": 0, "JCC SECRET": 0, "IND": 0, "MEM": 0, "MEM SECRET": 0, "MASK": 0}
    out = []
    for f in order:
        name, body = funcs[f]
        out.append("")
        out.append("== %s  (%#x, %d instructions)" % (short(name), f, len(body)))
        for addr, text in body:
            tags = []
            op = text.split()[0] if text else ""
            if re.match(r"j(?!mp)\w+$", op):
                tags.append("JCC")
                total["JCC"] += 1
                g = jcc_kind(addr, text)
                if addr in secret:
                    tags.append("SECRET (memcheck)")
                    total["JCC SECRET"] += 1
                if g:
                    tags.append(g)
            elif re.match(r"(call|jmp)$", op) and "*" in text and "(%rip)" not in text:
                tags.append("IND")
                total["IND"] += 1
                reg = text.split("*", 1)[1].strip()
                fixed = None
                for k in range(body.index((addr, text)) - 1, max(-1, body.index((addr, text)) - 40), -1):
                    t2 = body[k][1]
                    if re.search(r",%s$" % re.escape(reg), t2.split("#")[0].strip()):
                        m2 = re.search(r"# ([0-9a-f]+)", t2)
                        if m2 and t2.startswith("lea"):
                            fixed = name_of(int(m2.group(1), 16))
                        elif m2 and t2.startswith("mov") and "(%rip)" in t2:
                            slot = int(m2.group(1), 16)
                            fixed = dyn.get(slot) or name_of(read64(slot))
                        break
                tags.append(("fixed target " + short(fixed)) if fixed else "target from data (see text)")
            if re.match(r"(cmov|set|sbb|adc)", op):
                tags.append("MASK")
                total["MASK"] += 1
            if re.search(r"\(%\w*,%\w+(,\d)?\)", text) and "nop" not in text and not op.startswith("lea"):
                tags.append("MEM")
                total["MEM"] += 1
                if addr in secret and "Use of" in secret[addr]:
                    tags.append("SECRET (memcheck)")
                    total["MEM SECRET"] += 1
            t = target(text) if op in ("call", "jmp") else None
            note = ""
            if t is not None and "*" in text:
                note = "  -> " + short(name_of(t))
            line = "  %x  %-60s%s" % (addr, short(re.sub(r"[0-9a-f]+ <(.*)>", r"<\1>", text))[:60], note)
            if tags:
                line += "   ; " + " ".join(tags)
            if full or tags or len(body) <= 100 or note:
                out.append(line)
    print("Getter %s: %d functions on its secret path (calls followed from the export)." % (getter, len(order)))
    print("Not listed (allocation, copying, panics, formatting, decoding the public points):")
    for s in sorted(short(x) for x in skipped):
        print("  " + s)
    print("Totals: %d conditional jumps, of which memcheck found %d to depend on the secret;"
          " %d indirect branches; %d indexed memory operands, of which %d with a secret address;"
          " %d cmov/setcc/sbb/adc." % (total["JCC"], total["JCC SECRET"], total["IND"], total["MEM"],
                                       total["MEM SECRET"], total["MASK"]))
    print("\n".join(out))


if __name__ == "__main__":
    main()
