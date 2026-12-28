#!/usr/bin/env python3
# Copyright (c) 2026, The Veylorah Project
#
# Sorts memcheck's reports from ctime_test into the three kinds that matter for a
# constant-time verdict, from the program's machine code.
#
# usage: classify.py PROGRAM MEMCHECK_LOG
#
#   guard    a conditional jump whose one side goes straight to a call of a Rust panic
#            function (core::panicking::*: overflow checks, which the release profile turns
#            on, and similar). The process aborts if the jump is ever taken, as a panic
#            cannot unwind out of the library's `extern "C"` functions; on every run that
#            returns, it went the same way. Listed, not a failure.
#   decision a conditional jump on a truth value (a subtle::Choice made a bool), in one of the
#            functions listed in DECISIONS below: the library
#            rejecting a secret it cannot accept (a non-canonical scalar, a zero blind). Its
#            outcome is the function's return status, public by design, and the harness's
#            assumption on every secret (below 2**252, lowest bit set) fixes it. Listed, not
#            a failure.
#   LEAK     anything else: a conditional jump on secret data, or a memory address computed
#            from it ("Use of uninitialised value of size N"). A failure.
#
# Every report is classified by the address of its first frame. The program must be linked
# without position independence (-no-pie) so that memcheck's addresses are the file's.
#
# Exit status: 0 no LEAK, 1 at least one LEAK.
import re
import struct
import subprocess
import sys

# (function the jump is in, as demangled: a regular expression matched at the start; what
# the decision is)
DECISIONS = [
    (re.escape("<dalek_ff_group::ciphersuite::Ed25519 as ciphersuite::Ciphersuite>::read_F"),
     "rejects a non-canonical scalar encoding (CtOption -> Result)"),
    (re.escape("<helioselene::ciphersuite::Selene as ciphersuite::Ciphersuite>::read_F"),
     "rejects a non-canonical scalar encoding (CtOption -> Result)"),
    (re.escape("<dalek_ff_group::Scalar as ff::PrimeField>::from_repr"),
     "rejects a non-canonical scalar encoding (CtOption -> Option)"),
    (r"<ec_divisors::ScalarDecomposition<[\w:]+>>::new$",
     "rejects a zero scalar (ScalarDecomposition::new -> None)"),
    (re.escape("<dalek_ff_group::EdwardsPoint as ec_divisors::DivisorCurve>::to_xy"),
     "rejects the identity point (to_xy -> None); the blind times a fixed generator"),
]

PANIC = re.compile(r"^(core::panicking::|core::option::unwrap_failed|core::option::expect_failed|"
                   r"core::result::unwrap_failed|core::slice::index::|core::panicking$)")


def run(*cmd):
    return subprocess.run(cmd, check=True, capture_output=True, text=True).stdout


def main():
    prog, log = sys.argv[1], sys.argv[2]

    # Sections, to read GOT slots.
    sections = []
    for line in run("readelf", "-S", "-W", prog).splitlines():
        m = re.match(r"\s*\[\s*\d+\]\s+(\S+)\s+(\S+)\s+([0-9a-f]+)\s+([0-9a-f]+)\s+([0-9a-f]+)", line)
        if m and m.group(2) != "NOBITS":
            sections.append((int(m.group(3), 16), int(m.group(4), 16), int(m.group(5), 16)))
    data = open(prog, "rb").read()

    def read64(addr):
        for va, off, size in sections:
            if va <= addr < va + size and va != 0:
                return struct.unpack_from("<Q", data, off + addr - va)[0]
        return None

    symbols = {}
    for line in run("nm", "-C", "--defined-only", prog).splitlines():
        parts = line.split(" ", 2)
        if len(parts) == 3 and parts[1] in "tTwW":
            symbols.setdefault(int(parts[0], 16), parts[2])
    # Dynamic relocations: GOT slots filled by the loader.
    for line in run("objdump", "-R", "-C", prog).splitlines():
        m = re.match(r"([0-9a-f]+)\s+R_X86_64_(GLOB_DAT|JUMP_SLOT)\s+(\S+)", line)
        if m:
            symbols.setdefault(-int(m.group(1), 16), m.group(3).split("@")[0])

    insns = {}
    order = []
    func_of = {}
    current = None
    for line in run("objdump", "-d", "-C", "--no-show-raw-insn", prog).splitlines():
        m = re.match(r"^([0-9a-f]+) <(.*)>:$", line)
        if m:
            current = m.group(2)
            continue
        m = re.match(r"^\s+([0-9a-f]+):\s+(.*)$", line)
        if m:
            a = int(m.group(1), 16)
            insns[a] = m.group(2).strip()
            order.append(a)
            func_of[a] = current
    index = {a: i for i, a in enumerate(order)}

    def call_target(text):
        m = re.match(r"call\s+([0-9a-f]+) <", text)
        if m:
            return symbols.get(int(m.group(1), 16), "?")
        m = re.search(r"call\s+\*0x[0-9a-f]+\(%rip\)\s+# ([0-9a-f]+)", text)
        if m:
            slot = int(m.group(1), 16)
            if -slot in symbols:
                return symbols[-slot]
            target = read64(slot)
            if target:
                return symbols.get(target, "?")
        return None

    def leads_to_panic(start):
        """Code from start, following unconditional jumps but no conditional one, reaches a
        call of a panic function within a few dozen instructions."""
        i = index.get(start)
        for _ in range(60):
            if i is None or i >= len(order):
                return None
            text = insns[order[i]]
            if text.startswith("call"):
                t = call_target(text)
                if t and PANIC.match(t):
                    return t
                # formatting a panic message calls <T as Display>::fmt only by address
                if t is None:
                    return None
                i += 1
                continue
            m = re.match(r"jmp\s+([0-9a-f]+)\b", text)
            if m:
                i = index.get(int(m.group(1), 16))
                continue
            if re.match(r"(j\w+|ret|ud2|int3|hlt)\b", text):
                return None
            i += 1
        return None

    def on_choice(addr):
        """The jump tests a byte-sized truth value (a subtle::Choice turned into a bool)."""
        i = index.get(addr)
        for k in range(1, 4):
            if i is None or i - k < 0:
                return False
            t = insns[order[i - k]]
            if re.match(r"(cmp\s+\$0x1,%[a-d]l|cmp\s+\$0x1,%(sil|dil|bpl|spl|r\d+b)|test\s+(%\w+l),\3)$", t):
                return True
        return False

    reports = {}
    kind_of = {}
    lines = open(log, errors="replace").read().splitlines()
    for n, line in enumerate(lines):
        if "Conditional jump or move depends" in line:
            kind = "jump"
        elif "Use of uninitialised value of size" in line:
            kind = "address"
        elif re.search(r"==\d+== (Invalid|Syscall param|Mismatched|Source and dest)", line):
            kind = "other"
        else:
            continue
        m = re.search(r"at 0x([0-9A-F]+):", lines[n + 1]) if n + 1 < len(lines) else None
        addr = int(m.group(1), 16) if m else -1
        reports[addr] = reports.get(addr, 0) + 1
        kind_of[addr] = kind

    leaks = 0
    rows = []
    for addr in sorted(reports):
        kind, text, fn = kind_of[addr], insns.get(addr, "?"), func_of.get(addr, "?")
        verdict, why = "LEAK", ""
        if kind == "jump":
            m = re.match(r"(j\w+)\s+([0-9a-f]+)", text)
            if m and m.group(1) != "jmp":
                taken = int(m.group(2), 16)
                i = index.get(addr)
                fall = order[i + 1] if i is not None and i + 1 < len(order) else None
                p = leads_to_panic(taken) or (fall and leads_to_panic(fall))
                if p:
                    verdict, why = "guard", "one side calls " + p
                else:
                    for prefix, what in DECISIONS:
                        if fn and re.match(prefix, fn) and on_choice(addr):
                            verdict, why = "decision", what
                            break
                    else:
                        why = "secret-dependent conditional jump"
            else:
                why = "conditional move or other instruction on secret data"
        elif kind == "address":
            why = "memory address computed from secret data"
        else:
            why = "memcheck reported a memory error"
        leaks += verdict == "LEAK"
        rows.append((verdict, addr, reports[addr], fn, text, why))

    counts = {}
    for r in rows:
        counts[r[0]] = counts.get(r[0], 0) + 1
    for verdict in ("LEAK", "decision", "guard"):
        sel = [r for r in rows if r[0] == verdict]
        if not sel:
            continue
        print("%s: %d site(s)" % (verdict, len(sel)))
        for _, addr, cnt, fn, text, why in sel:
            print("  %#x  %6d report(s)  %s\n      %s  -- %s" % (addr, cnt, fn, text, why))
    print("summary: %d LEAK, %d decision, %d guard site(s); %d report(s) in all"
          % (counts.get("LEAK", 0), counts.get("decision", 0), counts.get("guard", 0), sum(reports.values())))
    return 1 if leaks else 0


if __name__ == "__main__":
    sys.exit(main())
