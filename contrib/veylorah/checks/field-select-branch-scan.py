#!/usr/bin/env python3
# Copyright (c) 2026, The Veylorah Project
"""Regression check for branch-selected field reductions in x86-64 ELF builds.

The Helios/Selene field reduction adds `carry_mask & constant`. A compiler may emit that as

    movabs $constant, %reg ; jb/jae +n ; xor %reg, %reg

which makes the executed path depend on a secret carry.

Give this script the Rust static library, or any program that links it. For each file:

  PASS          x86-64 ELF, constant-load threshold reached in executable sections, known pattern absent
  FAIL          the pattern is present
  INCONCLUSIVE  not an x86-64 ELF file or archive, or the field code could not be found in
                executable sections, so nothing can be said about it

Exit status: 0 only if every file passed, 1 if any failed, 2 if none failed but any was
inconclusive. This checks one instruction shape. A pass is not a proof of constant time.
"""
import re
import struct
import sys

# The two reduction constants (2**255 - modulus, and twice that) as 64-bit limbs, little endian.
HIGH_LIMBS = [bytes.fromhex("d0192ccdc56f9511"), bytes.fromhex("e80c96e6e2b7ca08")]
LOW_LIMBS = [bytes.fromhex("5ac41de4925ecf0c"), bytes.fromhex("ad20ee2097f47a06")]
MOVABS = rb"[\x48\x49][\xb8-\xbf]"          # REX.W mov $imm64, %r64
SHORT_JB_JAE = rb"[\x72\x73][\x02-\x08]"    # jb / jae over the next one or two instructions
XOR_REG_REG = rb"[\x41\x44\x45]?[\x31\x33][\xc0-\xff]"
# The field code loads each constant as an immediate many times once it is inlined. Fewer
# loads than this in executable sections means the implementation was not found.
MIN_CONSTANT_LOADS = 16

EM_X86_64 = 62
SHF_EXECINSTR = 0x4
SHT_NOBITS = 8


class Inconclusive(Exception):
    pass


def elf_exec_sections(data, what):
    """Returns the bytes of every executable section of one x86-64 ELF image."""
    if len(data) < 64 or data[:4] != b"\x7fELF":
        raise Inconclusive(f"{what} is not an ELF file")
    if data[4] != 2 or data[5] != 1:
        raise Inconclusive(f"{what} is not a 64-bit little-endian ELF file")
    if struct.unpack_from("<H", data, 16)[0] not in (1, 2, 3):
        raise Inconclusive(f"{what} is not a relocatable object, executable, or shared object")
    machine = struct.unpack_from("<H", data, 18)[0]
    if machine != EM_X86_64:
        raise Inconclusive(f"{what} is not built for x86-64 (ELF machine {machine})")
    shoff = struct.unpack_from("<Q", data, 40)[0]
    shentsize, shnum = struct.unpack_from("<HH", data, 58)
    if shoff == 0 or shnum == 0 or shentsize < 64 or shoff + shentsize * shnum > len(data):
        raise Inconclusive(f"{what} has no readable section table")
    out = []
    for i in range(shnum):
        base = shoff + i * shentsize
        sh_type = struct.unpack_from("<I", data, base + 4)[0]
        flags, _addr, offset, size = struct.unpack_from("<QQQQ", data, base + 8)
        if flags & SHF_EXECINSTR and sh_type != SHT_NOBITS:
            if offset + size > len(data):
                raise Inconclusive(f"{what} has a section outside the file")
            out.append(data[offset:offset + size])
    return out


def archive_members(data):
    """Yields (name, bytes) for each member of a System V `ar` archive."""
    pos = 8
    while pos < len(data):
        if len(data) - pos < 60:
            raise Inconclusive("incomplete archive member header")
        header = data[pos:pos + 60]
        if header[58:60] != b"`\n":
            raise Inconclusive("archive member header is damaged")
        name = header[:16].decode("latin-1").strip()
        size_field = header[48:58].strip()
        if not size_field.isdigit():
            raise Inconclusive("archive member size is damaged")
        size = int(size_field)
        body = data[pos + 60:pos + 60 + size]
        if len(body) != size:
            raise Inconclusive("archive is truncated")
        if size & 1 and data[pos + 60 + size:pos + 61 + size] != b"\n":
            raise Inconclusive("missing or invalid archive member padding")
        yield name, body
        pos += 60 + size + (size & 1)


def executable_code(path):
    data = open(path, "rb").read()
    if data[:8] == b"!<arch>\n":
        chunks, objects = [], 0
        for name, body in archive_members(data):
            if name in ("/", "//", "/SYM64/"):
                continue
            chunks.extend(elf_exec_sections(body, f"archive member {name}"))
            objects += 1
        if objects == 0:
            raise Inconclusive("archive holds no ELF objects")
        return chunks
    return elf_exec_sections(data, "file")


def scan(path):
    chunks = executable_code(path)
    if not chunks:
        raise Inconclusive("no executable sections")
    loads = hits = 0
    for code in chunks:
        for limb in HIGH_LIMBS + LOW_LIMBS:
            loads += len(re.findall(MOVABS + re.escape(limb), code, re.S))
        for limb in HIGH_LIMBS:
            hits += len(re.findall(MOVABS + re.escape(limb) + SHORT_JB_JAE + XOR_REG_REG, code, re.S))
    if hits == 0 and loads < MIN_CONSTANT_LOADS:
        raise Inconclusive(
            f"field code not found in executable sections ({loads} constant loads, "
            f"need at least {MIN_CONSTANT_LOADS})")
    return loads, hits


def main(argv):
    if len(argv) < 2:
        print("usage: field-select-branch-scan.py FILE...", file=sys.stderr)
        return 2
    failed = inconclusive = False
    for path in argv[1:]:
        try:
            loads, hits = scan(path)
        except Inconclusive as reason:
            print(f"INCONCLUSIVE {path}: {reason}")
            inconclusive = True
            continue
        except OSError as error:
            print(f"INCONCLUSIVE {path}: {error}")
            inconclusive = True
            continue
        if hits:
            print(f"FAIL {path}: {hits} branch-selected reductions ({loads} constant loads in executable code)")
            failed = True
        else:
            print(f"PASS {path}: known branch-selected reduction pattern absent ({loads} constant loads in executable code)")
    return 1 if failed else 2 if inconclusive else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
