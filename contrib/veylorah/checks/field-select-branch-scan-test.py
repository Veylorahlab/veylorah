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


def coff_sections(code, executable=True):
    """One code section and its 40-byte header, for a COFF object or PE image."""
    flags = 0x60000020 if executable else 0x40000040
    return lambda offset: struct.pack("<8sIIIIIIHHI", b".text", len(code), 0x1000, len(code), offset, 0, 0, 0, 0, flags)


def coff_object(code, machine=0x8664, executable=True, big=False):
    if big:
        header = struct.pack("<HHHH", 0, 0xFFFF, 2, machine) + b"\0" * 36 + struct.pack("<III", 1, 0, 0)
    else:
        header = struct.pack("<HHIIIHH", machine, 1, 0, 0, 0, 0, 0)
    offset = len(header) + 40
    return header + coff_sections(code, executable)(offset) + code


def pe(code, machine=0x8664, executable=True):
    dos = b"MZ" + b"\0" * 58 + struct.pack("<I", 64)
    coff = b"PE\0\0" + struct.pack("<HHIIIHH", machine, 1, 0, 0, 0, 16, 0x22)
    optional = b"\0" * 16
    offset = len(dos) + len(coff) + len(optional) + 40
    return dos + coff + optional + coff_sections(code, executable)(offset) + code


def macho(code, cpu=0x01000007, instructions=True):
    """A minimal 64-bit Mach-O object with one section."""
    flags = 0x80000400 if instructions else 0
    offset = 32 + 72 + 80
    section = struct.pack("<16s16sQQIIIIIIII", b"__text", b"__TEXT", 0, len(code), offset, 2, 0, 0, flags, 0, 0, 0)
    segment = struct.pack("<II16sQQQQIIII", 0x19, 72 + 80, b"", 0, len(code), offset, len(code), 7, 7, 1, 0)
    return struct.pack("<IIIIIIII", 0xFEEDFACF, cpu, 0, 1, 1, 72 + 80, 0, 0) + segment + section + code


def fat(slices):
    out, offset = struct.pack(">II", 0xCAFEBABE, len(slices)), 8 + 20 * len(slices)
    for cpu, body in slices:
        out += struct.pack(">IIIII", cpu, 0, offset, len(body), 0)
        offset += len(body)
    return out + b"".join(body for _cpu, body in slices)


def bsd_archive(members):
    out = b"!<arch>\n"
    for name, body in members:
        stored = name.encode() + b"\0" * (-len(name) % 4)
        size = len(stored) + len(body)
        out += f"{'#1/' + str(len(stored)):<16}{0:<12}{0:<6}{0:<6}{'644':<8}{size:<10}".encode() + b"`\n" + stored + body
        if size & 1:
            out += b"\n"
    return out


# arm64 instruction encoders
def a64(*words):
    return struct.pack(f"<{len(words)}I", *words)


def a64_load(reg, limb):
    value = int.from_bytes(limb, "little")
    parts = [(value >> (16 * hw)) & 0xFFFF for hw in range(4)]
    return [0xD2800000 | parts[0] << 5 | reg] + [0xF2800000 | hw << 21 | parts[hw] << 5 | reg for hw in (1, 2, 3)]


A_HIGH, A_LOW = a64_load(15, HIGH), a64_load(13, LOW)
A_NOP, A_ADDS = 0xD503201F, 0xAB0D0108                    # nop ; adds x8, x8, x13
A_AND = [0x8A0D018D, 0x8A0F018C]                          # and x13,x12,x13 ; and x12,x12,x15
A_CLEAR = [0xAA1F03EF, 0xAA1F03ED]                        # mov x15,xzr ; mov x13,xzr
# The compiler interleaves other instructions with the mov/movk sequence.
A_GOOD = a64(A_HIGH[0], A_NOP, *A_HIGH[1:], A_ADDS, A_LOW[0], A_NOP, *A_LOW[1:], *A_AND, A_ADDS)
A_SKIP_LOAD = a64(*A_CLEAR, 0x54000000 | 9 << 5 | 3, *A_HIGH, *A_LOW, A_ADDS)       # b.lo over both loads
A_CLEARED = a64(*A_HIGH, *A_LOW, 0xB5000000 | 3 << 5 | 12, *A_CLEAR, A_ADDS)        # cbnz x12 over the clears
A_NEAR = a64(*A_HIGH, *A_LOW, 0x36000000 | 2 << 19 | 2 << 5 | 3, A_NOP, A_ADDS)     # tbz x3,#2 over an unrelated nop
A_FAR = a64(*A_HIGH, *A_LOW, 0x54000000 | 400 << 5 | 2, A_ADDS)                     # b.hs to a distant handler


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
    # Windows
    ("PE program, branch-free", pe((LOAD + CMOV) * 20), 0),
    ("PE program with one branch-selected reduction", pe((LOAD + CMOV) * 20 + LOAD + BRANCH), 1),
    ("PE program, constants in a section that is not code", pe((LOAD + BRANCH) * 20, executable=False), 2),
    ("PE program for another architecture", pe((LOAD + CMOV) * 20, machine=0x14C), 2),
    ("PE program with a section outside the file", pe((LOAD + CMOV) * 20)[:-40], 2),
    ("MZ file with no PE header", b"MZ" + b"\0" * 58 + struct.pack("<I", 64) + b"XX\0\0" + b"\0" * 64, 2),
    ("COFF object, branch-free", coff_object((LOAD + CMOV) * 20), 0),
    ("COFF object with one branch-selected reduction", coff_object((LOAD + CMOV) * 20 + LOAD + BRANCH), 1),
    ("COFF big object with one branch-selected reduction", coff_object(LOAD + BRANCH, big=True), 1),
    ("archive of COFF objects with one bad object",
     archive([("a.o", coff_object((LOAD + CMOV) * 20)), ("b.o", coff_object(LOAD + BRANCH))]), 1),
    # macOS
    ("Mach-O x86-64, branch-free", macho((LOAD + CMOV) * 20), 0),
    ("Mach-O x86-64 with one branch-selected reduction", macho((LOAD + CMOV) * 20 + LOAD + BRANCH), 1),
    ("Mach-O, constants in a section that is not code", macho((LOAD + BRANCH) * 20, instructions=False), 2),
    ("Mach-O for another architecture", macho((LOAD + CMOV) * 20, cpu=7), 2),
    ("Mach-O with a section outside the file", macho((LOAD + CMOV) * 20)[:-40], 2),
    ("universal file, both slices branch-free", fat([(0x01000007, macho((LOAD + CMOV) * 20)), (0x0100000C, macho(A_GOOD * 10, cpu=0x0100000C))]), 0),
    ("universal file, arm64 slice bad", fat([(0x01000007, macho((LOAD + CMOV) * 20)), (0x0100000C, macho(A_GOOD * 10 + A_CLEARED, cpu=0x0100000C))]), 1),
    ("universal file, one slice without the field code", fat([(0x01000007, macho((LOAD + CMOV) * 20)), (0x0100000C, macho(A_GOOD, cpu=0x0100000C))]), 2),
    ("BSD archive with a long member name", bsd_archive([("a-rather-long-member-name.o", macho(A_GOOD * 10, cpu=0x0100000C))]), 0),
    ("BSD archive with one bad object",
     bsd_archive([("a.o", macho(A_GOOD * 10, cpu=0x0100000C)), ("b.o", macho(A_SKIP_LOAD, cpu=0x0100000C))]), 1),
    # arm64
    ("arm64 field code, branch-free", elf(A_GOOD * 10, machine=183), 0),
    ("arm64 branch over the constant load", elf(A_GOOD * 10 + A_SKIP_LOAD, machine=183), 1),
    ("arm64 branch over clearing the constant", elf(A_GOOD * 10 + A_CLEARED, machine=183), 1),
    ("arm64 unrecognised short branch next to a constant", elf(A_GOOD * 10 + A_NEAR, machine=183), 2),
    ("arm64 distant branch next to a constant (overflow handler)", elf(A_GOOD * 10 + A_FAR, machine=183), 0),
    ("arm64 too few constant loads", elf(A_GOOD * 3, machine=183), 2),
    ("arm64 constants as x86 immediates only", elf((LOAD + CMOV) * 20, machine=183), 2),
    ("arm64 PE program with a bad reduction", pe(A_GOOD * 10 + A_SKIP_LOAD, machine=0xAA64), 1),
    ("ELF for an unsupported architecture", elf((LOAD + CMOV) * 20, machine=40), 2),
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
