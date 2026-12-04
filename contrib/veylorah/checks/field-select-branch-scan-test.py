#!/usr/bin/env python3
# Copyright (c) 2026, The Veylorah Project
"""Tests for field-select-branch-scan.py using small synthetic files. Run: python3 <this file>"""
import importlib.util
import os
import struct
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("scan", os.path.join(HERE, "field-select-branch-scan.py"))
scan = importlib.util.module_from_spec(spec)
spec.loader.exec_module(scan)

HIGH, LOW = scan.HIGH_LIMBS[0], scan.LOW_LIMBS[0]
LOAD = b"\x49\xbd" + LOW + b"\x48\xbb" + HIGH            # movabs $lo,%r13 ; movabs $hi,%rbx
BRANCH = b"\x72\x05\x45\x31\xed\x31\xdb"                  # jb +5 ; xor %r13d,%r13d ; xor %ebx,%ebx
CMOV = b"\x4c\x0f\x43\xe8\x48\x0f\x43\xd8"                # cmovae %rax,%r13 ; cmovae %rax,%rbx


def elf(code, machine=62, executable=True, data=b""):
    """A minimal ELF64 relocatable file with one code section and one data section."""
    sections = [(code, 0x6 if executable else 0x2), (data, 0x3)]
    body, headers, offset = b"", [b"\0" * 64], 64
    for content, flags in sections:
        headers.append(struct.pack("<IIQQQQIIQQ", 0, 1, flags, 0, offset, len(content), 0, 0, 1, 0))
        body += content
        offset += len(content)
    ident = b"\x7fELF" + bytes([2, 1, 1, 0]) + b"\0" * 8
    header = ident + struct.pack("<HHIQQQIHHHHHH", 1, machine, 1, 0, 0, offset, 0, 64, 0, 0, 64, len(headers), 0)
    return header + body + b"".join(headers)


def archive(members):
    out = b"!<arch>\n"
    for name, body in members:
        out += f"{name + '/':<16}{0:<12}{0:<6}{0:<6}{'644':<8}{len(body):<10}".encode() + b"`\n" + body
        if len(body) & 1:
            out += b"\n"
    return out


CASES = [
    # (name, file contents, expected exit status)
    ("field code, branch-free", elf((LOAD + CMOV) * 20), 0),
    ("field code with one branch-selected reduction", elf((LOAD + CMOV) * 20 + LOAD + BRANCH), 1),
    ("only the branch pattern", elf(LOAD + BRANCH), 1),
    ("one reduction constant and nothing else", HIGH, 2),
    ("constants in a data section only", elf(b"\x90" * 64, data=(LOAD + BRANCH) * 20), 2),
    ("constants in a section that is not executable", elf((LOAD + CMOV) * 20, executable=False), 2),
    ("too few constant loads to be the field code", elf((LOAD + CMOV) * 3), 2),
    ("ELF for another architecture", elf((LOAD + CMOV) * 20, machine=183), 2),
    ("not an ELF file", b"MZ" + b"\0" * 200, 2),
    ("truncated ELF header", b"\x7fELF\x02\x01", 2),
    ("archive of branch-free objects", archive([("a.o", elf((LOAD + CMOV) * 10)), ("b.o", elf((LOAD + CMOV) * 10))]), 0),
    ("archive with one bad object", archive([("a.o", elf((LOAD + CMOV) * 20)), ("b.o", elf(LOAD + BRANCH))]), 1),
    ("unknown member after qualifying object", archive([("a.o", elf((LOAD + CMOV) * 20)), ("unknown", b"opaque")]), 2),
    ("trailing partial header", archive([("a.o", elf((LOAD + CMOV) * 20))]) + b"tail", 2),
    ("missing final padding", archive([("a.o", elf((LOAD + CMOV) * 20 + b"x"))])[:-1], 2),
    ("invalid final padding", archive([("a.o", elf((LOAD + CMOV) * 20 + b"x"))])[:-1] + b"x", 2),
    ("unsupported ELF type", elf((LOAD + CMOV) * 20)[:16] + b"\x04\x00" + elf((LOAD + CMOV) * 20)[18:], 2),
    ("archive without ELF objects", archive([("note.txt", b"hello")]), 2),
]


def main():
    failures = 0
    with tempfile.TemporaryDirectory() as tmp:
        for name, contents, expected in CASES:
            path = os.path.join(tmp, "case.bin")
            with open(path, "wb") as f:
                f.write(contents)
            stdout, sys.stdout = sys.stdout, open(os.devnull, "w")
            try:
                status = scan.main(["scan", path])
            finally:
                sys.stdout.close()
                sys.stdout = stdout
            ok = status == expected
            failures += not ok
            print(f"{'ok  ' if ok else 'FAIL'} {name}: exit {status}, expected {expected}")
        status = scan.main(["scan"])
        print(f"{'ok  ' if status == 2 else 'FAIL'} no arguments: exit {status}, expected 2")
        failures += status != 2
    print(f"{len(CASES) + 1 - failures} of {len(CASES) + 1} passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
