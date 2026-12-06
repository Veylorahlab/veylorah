#!/usr/bin/env python3
# Copyright (c) 2026, The Veylorah Project
"""Regression check for branch-selected field reductions in built programs and libraries.

The Helios/Selene field reduction adds `carry_mask & constant`. A compiler may instead emit a
conditional jump around the constant, which makes the executed path depend on a secret carry.

On x86-64 the known shape is

    movabs $constant, %reg ; jb/jae +n ; xor %reg, %reg

On arm64 the constant is built with `mov`/`movk`, and the shape looked for is a short forward
conditional branch (`b.cond`, `cbz`, `cbnz`, `tbz`, `tbnz`) that jumps over part of that
sequence, or over an instruction that clears the register just after it.

Give this script the Rust static library, or any program that links it. Supported files:
ELF, PE/COFF (Windows programs and objects) and Mach-O (including universal files), for x86-64
and arm64, and `ar` archives of such objects. For each file:

  PASS          the field code was found in executable sections and the shape is absent
  FAIL          the shape is present
  INCONCLUSIVE  the file is not a supported format or architecture, the field code could not be
                found in executable sections, or (arm64 only) a short conditional branch sits
                next to a reduction constant in a way this script does not recognise

Exit status: 0 only if every file passed, 1 if any failed, 2 if none failed but any was
inconclusive. This checks one instruction shape per architecture. A pass is not a proof of
constant time. The arm64 shape is derived from how the compiler builds the constant; it has not
been confirmed against a known-bad arm64 build.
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

X86_64, ARM64 = "x86-64", "arm64"
ELF_MACHINES = {62: X86_64, 183: ARM64}
COFF_MACHINES = {0x8664: X86_64, 0xAA64: ARM64}
MACHO_CPUS = {0x01000007: X86_64, 0x0100000C: ARM64}
SHF_EXECINSTR = 0x4
SHT_NOBITS = 8
COFF_CODE = 0x00000020 | 0x20000000      # IMAGE_SCN_CNT_CODE | IMAGE_SCN_MEM_EXECUTE
COFF_UNINITIALIZED = 0x00000080
MACHO_INSTRUCTIONS = 0x80000000 | 0x00000400   # S_ATTR_PURE_INSTRUCTIONS | S_ATTR_SOME_INSTRUCTIONS
LC_SEGMENT_64 = 0x19

# arm64: how far a `movk` may follow its `mov`, and what counts as a short forward branch.
ARM64_LOAD_WINDOW = 24
ARM64_SHORT_BRANCH = 12
ARM64_NEARBY = 6


class Inconclusive(Exception):
    pass


def elf_images(data, what):
    if len(data) < 64:
        raise Inconclusive(f"{what} is too short to be an ELF file")
    if data[4] != 2 or data[5] != 1:
        raise Inconclusive(f"{what} is not a 64-bit little-endian ELF file")
    if struct.unpack_from("<H", data, 16)[0] not in (1, 2, 3):
        raise Inconclusive(f"{what} is not a relocatable object, executable, or shared object")
    machine = struct.unpack_from("<H", data, 18)[0]
    if machine not in ELF_MACHINES:
        raise Inconclusive(f"{what} is built for an unsupported architecture (ELF machine {machine})")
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
    return [("ELF", ELF_MACHINES[machine], out)]


def coff_sections(data, what, table, count, machine):
    if machine not in COFF_MACHINES:
        raise Inconclusive(f"{what} is built for an unsupported architecture (COFF machine {machine:#x})")
    if count == 0 or table + 40 * count > len(data):
        raise Inconclusive(f"{what} has no readable section table")
    out = []
    for i in range(count):
        base = table + 40 * i
        size, offset = struct.unpack_from("<II", data, base + 16)
        characteristics = struct.unpack_from("<I", data, base + 36)[0]
        if characteristics & COFF_CODE and not characteristics & COFF_UNINITIALIZED and size:
            if offset == 0 or offset + size > len(data):
                raise Inconclusive(f"{what} has a section outside the file")
            out.append(data[offset:offset + size])
    return COFF_MACHINES[machine], out


def pe_images(data, what):
    if len(data) < 0x40:
        raise Inconclusive(f"{what} is too short to be a Windows program")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if pe + 24 > len(data) or data[pe:pe + 4] != b"PE\0\0":
        raise Inconclusive(f"{what} has no PE header")
    machine, count = struct.unpack_from("<HH", data, pe + 4)
    optional = struct.unpack_from("<H", data, pe + 20)[0]
    arch, out = coff_sections(data, what, pe + 24 + optional, count, machine)
    return [("PE", arch, out)]


def coff_object_images(data, what):
    if len(data) >= 56 and data[:4] == b"\0\0\xff\xff" and struct.unpack_from("<H", data, 4)[0] >= 2:
        machine = struct.unpack_from("<H", data, 6)[0]          # "bigobj" header
        count = struct.unpack_from("<I", data, 44)[0]
        table = 56
    else:
        machine, count = struct.unpack_from("<HH", data, 0)
        table = 20 + struct.unpack_from("<H", data, 16)[0]
    arch, out = coff_sections(data, what, table, count, machine)
    return [("COFF", arch, out)]


def macho_images(data, what):
    if len(data) < 32:
        raise Inconclusive(f"{what} is too short to be a Mach-O file")
    cpu, _sub, _type, ncmds, sizeofcmds = struct.unpack_from("<IIIII", data, 4)
    if cpu not in MACHO_CPUS:
        raise Inconclusive(f"{what} is built for an unsupported architecture (Mach-O cpu {cpu:#x})")
    if 32 + sizeofcmds > len(data):
        raise Inconclusive(f"{what} has load commands outside the file")
    out, pos = [], 32
    for _ in range(ncmds):
        if pos + 8 > 32 + sizeofcmds:
            raise Inconclusive(f"{what} has a damaged load command table")
        cmd, cmdsize = struct.unpack_from("<II", data, pos)
        if cmdsize < 8 or pos + cmdsize > 32 + sizeofcmds:
            raise Inconclusive(f"{what} has a damaged load command")
        if cmd == LC_SEGMENT_64:
            nsects = struct.unpack_from("<I", data, pos + 64)[0]
            if 72 + 80 * nsects > cmdsize:
                raise Inconclusive(f"{what} has a damaged segment command")
            for i in range(nsects):
                base = pos + 72 + 80 * i
                size = struct.unpack_from("<Q", data, base + 40)[0]
                offset = struct.unpack_from("<I", data, base + 48)[0]
                flags = struct.unpack_from("<I", data, base + 64)[0]
                if flags & MACHO_INSTRUCTIONS and size:
                    if offset == 0 or offset + size > len(data):
                        raise Inconclusive(f"{what} has a section outside the file")
                    out.append(data[offset:offset + size])
        pos += cmdsize
    return [("Mach-O", MACHO_CPUS[cpu], out)]


def fat_images(data, what, wide):
    count = struct.unpack_from(">I", data, 4)[0]
    entry = 32 if wide else 20
    if count == 0 or count > 16 or 8 + entry * count > len(data):
        raise Inconclusive(f"{what} is not a readable universal Mach-O file")
    out = []
    for i in range(count):
        base = 8 + entry * i
        offset, size = struct.unpack_from(">QQ" if wide else ">II", data, base + 8)
        if offset + size > len(data):
            raise Inconclusive(f"{what} has a slice outside the file")
        out.extend(object_images(data[offset:offset + size], f"{what} slice {i + 1}"))
    return out


def object_images(data, what):
    """Returns [(format, architecture, [bytes of each executable section])] for one object or program."""
    if data[:4] == b"\x7fELF":
        return elf_images(data, what)
    if data[:4] == b"\xcf\xfa\xed\xfe":
        return macho_images(data, what)
    if data[:4] == b"\xca\xfe\xba\xbe":
        return fat_images(data, what, False)
    if data[:4] == b"\xca\xfe\xba\xbf":
        return fat_images(data, what, True)
    if data[:2] == b"MZ":
        return pe_images(data, what)
    if len(data) >= 20 and (struct.unpack_from("<H", data, 0)[0] in COFF_MACHINES
                            or (len(data) >= 56 and data[:4] == b"\0\0\xff\xff")):
        return coff_object_images(data, what)
    raise Inconclusive(f"{what} is not an ELF, PE/COFF or Mach-O file")


def archive_members(data):
    """Yields (name, bytes) for each member of an `ar` archive (System V or BSD naming)."""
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
        if name.startswith("#1/"):                      # BSD: the name is stored first in the body
            length = name[3:]
            if not length.isdigit() or int(length) > size:
                raise Inconclusive("archive member name is damaged")
            name = body[:int(length)].rstrip(b"\0").decode("latin-1")
            body = body[int(length):]
        yield name, body
        pos += 60 + size + (size & 1)


def images(path):
    data = open(path, "rb").read()
    if data[:8] == b"!<arch>\n":
        out, objects = [], 0
        for name, body in archive_members(data):
            if name in ("/", "//", "/SYM64/") or name.startswith("__.SYMDEF"):
                continue
            out.extend(object_images(body, f"archive member {name}"))
            objects += 1
        if objects == 0:
            raise Inconclusive("archive holds no objects")
        return out
    return object_images(data, "file")


def scan_x86_64(chunks):
    loads = hits = 0
    for code in chunks:
        for limb in HIGH_LIMBS + LOW_LIMBS:
            loads += len(re.findall(MOVABS + re.escape(limb), code, re.S))
        for limb in HIGH_LIMBS:
            hits += len(re.findall(MOVABS + re.escape(limb) + SHORT_JB_JAE + XOR_REG_REG, code, re.S))
    return loads, hits, 0


def arm64_branch_target(word, index):
    """Index of the instruction a conditional branch jumps to, or None if `word` is not one."""
    if word & 0xFF000010 == 0x54000000:                   # b.cond
        offset = (word >> 5) & 0x7FFFF
        return index + (offset - (1 << 19) if offset >> 18 else offset)
    if word & 0x7E000000 == 0x34000000:                   # cbz / cbnz
        offset = (word >> 5) & 0x7FFFF
        return index + (offset - (1 << 19) if offset >> 18 else offset)
    if word & 0x7E000000 == 0x36000000:                   # tbz / tbnz
        offset = (word >> 5) & 0x3FFF
        return index + (offset - (1 << 14) if offset >> 13 else offset)
    return None


def scan_arm64(chunks):
    constants = [int.from_bytes(limb, "little") for limb in HIGH_LIMBS + LOW_LIMBS]
    loads = hits = unrecognised = 0
    for code in chunks:
        count = len(code) // 4
        words = struct.unpack_from(f"<{count}I", code, 0)
        found = []                                        # (register, first index, last index, indexes)
        for i, word in enumerate(words):
            if word & 0xFF800000 != 0xD2800000:           # mov x, #imm16 << (16 * hw)
                continue
            reg, shift, imm = word & 31, (word >> 21) & 3, (word >> 5) & 0xFFFF
            for constant in constants:
                parts = {hw: (constant >> (16 * hw)) & 0xFFFF for hw in range(4)}
                if not imm or parts[shift] != imm:
                    continue
                need = {hw for hw in range(4) if parts[hw] and hw != shift}
                used = [i]
                for j in range(i + 1, min(count, i + 1 + ARM64_LOAD_WINDOW)):
                    other = words[j]
                    if other & 31 != reg:
                        continue
                    if other & 0xFF800000 == 0xD2800000:
                        break                             # the register is reloaded
                    if other & 0xFF800000 == 0xF2800000:  # movk
                        hw = (other >> 21) & 3
                        if hw in need and (other >> 5) & 0xFFFF == parts[hw]:
                            need.discard(hw)
                            used.append(j)
                            if not need:
                                break
                        else:
                            break
                if not need:
                    found.append((reg, i, used[-1], set(used)))
        loads += len(found)
        if not found:
            continue
        for i, word in enumerate(words):
            target = arm64_branch_target(word, i)
            if target is None or not i < target <= i + ARM64_SHORT_BRANCH:
                continue
            skipped = range(i + 1, target)
            hit = near = False
            for reg, first, last, used in found:
                if last < i - ARM64_NEARBY or first > target + ARM64_NEARBY:
                    continue
                if any(k in used for k in skipped):
                    hit = True
                    break
                clears = (0xAA1F03E0 | reg, 0xD2800000 | reg, 0x52800000 | reg)   # mov x,xzr / mov x,#0 / mov w,#0
                if any(last < k <= last + 3 and words[k] in clears for k in skipped if k < count):
                    hit = True
                    break
                if first - ARM64_NEARBY <= i <= last + ARM64_NEARBY:
                    near = True
            hits += hit
            unrecognised += near and not hit
    return loads, hits, unrecognised


def scan(path):
    """Returns [(format, architecture, loads, hits)], one entry per architecture in the file."""
    by_arch = {}
    for kind, arch, chunks in images(path):
        entry = by_arch.setdefault(arch, [kind, []])
        entry[1].extend(chunks)
    results = []
    for arch, (kind, chunks) in sorted(by_arch.items()):
        if not chunks:
            raise Inconclusive(f"no executable sections for {arch}")
        loads, hits, unrecognised = (scan_arm64 if arch == ARM64 else scan_x86_64)(chunks)
        if hits == 0 and loads < MIN_CONSTANT_LOADS:
            raise Inconclusive(
                f"field code not found in executable sections for {arch} ({loads} constant loads, "
                f"need at least {MIN_CONSTANT_LOADS})")
        if hits == 0 and unrecognised:
            raise Inconclusive(
                f"{unrecognised} short conditional branches next to a reduction constant on {arch} "
                f"are not a recognised shape and need reading ({loads} constant loads)")
        results.append((kind, arch, loads, hits))
    return results


def main(argv):
    if len(argv) < 2:
        print("usage: field-select-branch-scan.py FILE...", file=sys.stderr)
        return 2
    failed = inconclusive = False
    for path in argv[1:]:
        try:
            results = scan(path)
        except Inconclusive as reason:
            print(f"INCONCLUSIVE {path}: {reason}")
            inconclusive = True
            continue
        except (OSError, struct.error) as error:
            print(f"INCONCLUSIVE {path}: {error}")
            inconclusive = True
            continue
        for kind, arch, loads, hits in results:
            if hits:
                print(f"FAIL {path} [{kind} {arch}]: {hits} branch-selected reductions "
                      f"({loads} constant loads in executable code)")
                failed = True
            else:
                print(f"PASS {path} [{kind} {arch}]: known branch-selected reduction pattern absent "
                      f"({loads} constant loads in executable code)")
    return 1 if failed else 2 if inconclusive else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
