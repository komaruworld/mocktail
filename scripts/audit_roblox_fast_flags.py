#!/usr/bin/env python3
"""Check the client-setting overrides Mocktail sends against libroblox.so.

Roblox applies an override only when its prefix matches the kind the flag is
registered with: "FFlag"/"FInt" for a static flag, "DFFlag"/"DFInt" for a
dynamic one. A value sent under the other prefix is dropped without a word:
every flag is registered in JNI_OnLoad, before Roblox is handed the overrides,
so none of them can still be claimed by a later registration.
This script reads the registration code of an x86_64 libroblox.so and
reports, for every override found in the sources:

  ok         the prefix matches the registered kind
  MISMATCH   the flag exists under the other kind: the override does nothing
  absent     this build has no flag of that name
  unknown    the flag is registered some other way; not checked

For integer flags it also prints the default compiled into the build, so a
value that would shrink one of Roblox's own budgets is easy to spot.

  scripts/audit_roblox_fast_flags.py path/to/lib/x86_64/libroblox.so

Flag names may be given after the library to check those instead of the ones
in src/. Needs numpy and the binutils objdump and readelf. The patterns were
checked against Roblox 2.742.1059; a build that registers its flags
differently reports them as unknown.
"""

import argparse
from pathlib import Path
import re
import struct
import subprocess
import sys

import numpy

FLAG_PATTERN = re.compile(r"\b(DF|SF|F)(Flag|Int|String|Log)([A-Za-z0-9_]+)$")
SOURCE_PATTERN = re.compile(r'"((?:DF|SF|F)(?:Flag|Int|String|Log)\w+)"')
KIND_OF_PREFIX = {"F": 1, "DF": 2, "SF": 4}
PREFIX_OF_KIND = {1: "F", 2: "DF", 4: "SF"}
# How far back from the name load the static initialiser is disassembled to
# follow the constants it keeps in registers.
LOOKBACK_BYTES = (0x400, 0x1000, 0x4000, 0x10000)
CALLER_SAVED = ("rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11")


def register_aliases():
    aliases = {}
    for names in (("rax", "eax", "ax", "al"), ("rbx", "ebx", "bx", "bl"),
                  ("rcx", "ecx", "cx", "cl"), ("rdx", "edx", "dx", "dl"),
                  ("rsi", "esi", "si", "sil"), ("rdi", "edi", "di", "dil"),
                  ("rbp", "ebp", "bp", "bpl"), ("rsp", "esp", "sp", "spl")):
        for name in names:
            aliases[name] = names[0]
    for index in range(8, 16):
        for suffix in ("", "d", "w", "b"):
            aliases[f"r{index}{suffix}"] = f"r{index}"
    return aliases


REGISTERS = register_aliases()


class Library:
    def __init__(self, path):
        self.path = str(path)
        self.data = Path(path).read_bytes()
        self.sections = []
        listing = subprocess.run(["readelf", "-SW", self.path], check=True,
                                 capture_output=True, text=True).stdout
        for line in listing.splitlines():
            match = re.match(
                r"\s*\[\s*\d+\]\s+\S+\s+(\S+)\s+([0-9a-f]+)\s+([0-9a-f]+)"
                r"\s+([0-9a-f]+)\s+\S+\s+(\S*)", line)
            if match and match.group(1) != "NOBITS":
                kind, address, offset, size, flags = match.groups()
                self.sections.append((int(address, 16), int(offset, 16),
                                      int(size, 16), kind, flags))
        # Every 4-byte window of the code read as a rip-relative displacement,
        # turned into the address it would point at.
        self.targets = []
        image = numpy.frombuffer(self.data, dtype=numpy.uint8)
        for address, offset, size, kind, flags in self.sections:
            if "X" not in flags or kind != "PROGBITS":
                continue
            code = image[offset:offset + size].astype(numpy.uint32)
            displacement = (code[:-3] | code[1:-2] << 8 | code[2:-1] << 16
                            | code[3:] << 24).astype(numpy.int32)
            positions = numpy.arange(len(displacement), dtype=numpy.int64)
            self.targets.append(
                (address, displacement.astype(numpy.int64) + positions
                 + address + 4))

    def address_of(self, offset):
        for address, start, size, _, _ in self.sections:
            if address and start <= offset < start + size:
                return address + offset - start
        return None

    def offset_of(self, address):
        for start, offset, size, _, _ in self.sections:
            if start and start <= address < start + size:
                return offset + address - start
        return None

    def references(self, address):
        found = []
        for base, targets in self.targets:
            found += [base + int(index)
                      for index in numpy.nonzero(targets == address)[0]]
        return found

    def disassemble(self, start, stop):
        listing = subprocess.run(
            ["objdump", "-d", "--no-show-raw-insn", "-M", "intel",
             f"--start-address={start}", f"--stop-address={stop}", self.path],
            check=True, capture_output=True, text=True).stdout
        return [line.strip() for line in listing.splitlines()
                if re.match(r"\s+[0-9a-f]+:", line)]


def record_slot(lines, name_address):
    """Address of the record field the flag's name pointer is stored in."""
    for index, line in enumerate(lines):
        if f"# {name_address:x} " not in line or "lea" not in line:
            continue
        register = re.search(r"lea\s+(\w+),", line).group(1)
        for following in lines[index + 1:index + 4]:
            match = re.search(
                r"mov\s+QWORD PTR \[rip\+0x[0-9a-f]+\],%s\s+# ([0-9a-f]+)"
                % register, following)
            if match:
                return int(match.group(1), 16)
    return None


def stored_default(lines, value_address):
    """Constant the initialiser stores into the flag's value field."""
    known = {}
    default = None
    for line in lines:
        match = re.match(r"[0-9a-f]+:\s+(\S+)\s*(.*?)(\s+#.*)?$", line)
        if not match:
            continue
        operation, operands, comment = match.group(1, 2, 3)
        if operation == "mov" and f"# {value_address:x} " in (comment or ""):
            store = re.match(
                r"(?:DWORD|BYTE|QWORD|WORD) PTR \[rip\+0x[0-9a-f]+\],(\S+)$",
                operands)
            if store:
                source = store.group(1)
                default = (int(source, 16) if source.startswith("0x")
                           else known.get(REGISTERS.get(source)))
                continue
        if operation.startswith("call"):
            for register in CALLER_SAVED:
                known.pop(register, None)
            continue
        parts = operands.split(",", 1)
        destination = REGISTERS.get(parts[0].strip())
        if destination is None:
            continue
        source = parts[1].strip() if len(parts) == 2 else ""
        if operation == "mov" and re.fullmatch(r"0x[0-9a-f]+", source):
            known[destination] = int(source, 16)
        elif operation == "mov" and REGISTERS.get(source) in known:
            known[destination] = known[REGISTERS[source]]
        elif operation == "xor" and REGISTERS.get(source) == destination:
            known[destination] = 0
        elif operation not in ("cmp", "test", "push") \
                and not operation.startswith("j"):
            known.pop(destination, None)
    return default


def registered_kinds(library, value_address):
    """Kind masks the registration thunks pass for this flag's value field.

    A thunk is: lea rdx,[value]; mov ecx,<kind>; mov r8d,<type>; jmp register.
    """
    kinds = set()
    for reference in library.references(value_address):
        offset = library.offset_of(reference)
        if library.data[offset - 3:offset] == b"\x48\x8d\x15" \
                and library.data[offset + 4] == 0xb9:
            kinds.add(struct.unpack_from("<I", library.data, offset + 5)[0])
    return kinds


def audit(library, flag):
    """Returns (verdict, registered prefixes, default) for one override."""
    prefix, value_type, name = FLAG_PATTERN.match(flag).groups()
    offset = library.data.find(b"\0" + name.encode() + b"\0")
    if offset < 0:
        return "absent", "", None
    name_address = library.address_of(offset + 1)
    kinds = set()
    default = None
    for reference in library.references(name_address):
        slot = None
        for lookback in LOOKBACK_BYTES:
            lines = library.disassemble(reference - lookback, reference + 24)
            if slot is None:
                slot = record_slot(lines, name_address)
            if slot is None:
                break
            default = stored_default(lines, slot - 8)
            if default is not None:
                break
        if slot is not None:
            kinds |= registered_kinds(library, slot - 8)
    if not kinds:
        return "unknown", "", None
    registered = "/".join(sorted(PREFIX_OF_KIND.get(kind, hex(kind))
                                 for kind in kinds))
    verdict = "ok" if KIND_OF_PREFIX[prefix] in kinds else "MISMATCH"
    if value_type != "Int" or default is None:
        return verdict, registered, None
    # Integer flags are 32-bit and signed.
    return verdict, registered, default - (1 << 32 if default >> 31 else 0)


def flags_in_sources(root):
    flags = set()
    for path in sorted(Path(root).rglob("*.cc")):
        flags.update(SOURCE_PATTERN.findall(path.read_text(errors="replace")))
    return sorted(flags)


def main():
    parser = argparse.ArgumentParser(
        description=__doc__.split("\n\n")[0])
    parser.add_argument("library", help="x86_64 libroblox.so")
    parser.add_argument("flags", nargs="*",
                        help="overrides to check (default: those in src/)")
    arguments = parser.parse_args()
    flags = arguments.flags or flags_in_sources(
        Path(__file__).resolve().parent.parent / "src")
    for flag in flags:
        if not FLAG_PATTERN.match(flag):
            parser.error(f"{flag} is not a prefixed fast-flag name")
    library = Library(arguments.library)
    mismatches = 0
    for flag in flags:
        verdict, registered, default = audit(library, flag)
        detail = []
        if registered:
            detail.append(f"registered as {registered}")
        if default is not None:
            detail.append(f"default {default}")
        print(f"{verdict:9} {flag}" + (f"  ({', '.join(detail)})"
                                      if detail else ""))
        mismatches += verdict == "MISMATCH"
    return 1 if mismatches else 0


if __name__ == "__main__":
    sys.exit(main())
