#!/usr/bin/env python3
# Copyright (c) 2026 Jonatan R. Fischer
# SPDX-License-Identifier: Apache-2.0
"""Configure PIC32MX device configuration bits and merge Intel HEX images.

The PIC32MX boot flash (0x1FC00000, 12 KiB) holds the reset stub at offset 0
and the four DEVCFG words at offsets 0x2FF0..0x2FFC. This tool reads and
writes Intel HEX files using only the Python standard library, so it can run
as part of the Zephyr build without extra host dependencies.

Addresses are physical (0x1FC00000 for boot flash). Record types 00, 01, 02,
04 and 05 are supported; checksums are verified on input and regenerated on
output.
"""

import argparse
import sys

BOOT_BASE = 0x1FC00000
BOOT_SIZE = 0x3000
DEVCFG_BASE = 0x1FC02FF0
HEX_LINE_SIZE = 16
# boot_stub.S: lui $t0, 0x9D00 ; ori $t0, $t0, 0x0010
ENTRY_LUI = 0x3C089D00
ENTRY_ORI = 0x35080010

# (word index, name, bit shift, width, description)
DEVCFG_FIELDS = (
    # DEVCFG0 (DS60001156H Register 28-1)
    (0, "CP", 28, 1, "Code protect: 1=disabled, 0=enabled"),
    (0, "BWP", 24, 1, "Boot flash write protect: 1=writable"),
    (0, "PWP", 12, 8, "Program flash write protect (1's complement)"),
    (0, "ICESEL", 3, 1, "Debugger channel: 1=PG2, 0=PG1"),
    (0, "DEBUG", 0, 2, "Background debugger: 3=disabled, 2=enabled"),
    # DEVCFG1 (Register 28-2)
    (1, "FWDTEN", 23, 1, "Watchdog timer enable"),
    (1, "WDTPS", 17, 5, "Watchdog postscaler"),
    (1, "FCKSM", 14, 2, "Clock switching and monitor"),
    # PIC32MX-FIX-2: checked, no change needed. The encoding (3=/8,
    # 2=/4) and the "20 MHz PBCLK" comment in SOC_DEFAULTS are correct.
    (1, "FPBDIV", 12, 2, "Peripheral bus clock divider: 3=/8"),
    (1, "OSCIOFNC", 10, 1, "CLKO output: 1=disabled"),
    (1, "POSCMOD", 8, 2, "Primary oscillator: 2=HS"),
    (1, "IESO", 7, 1, "Internal-external switchover"),
    (1, "FSOSCEN", 5, 1, "Secondary oscillator enable"),
    (1, "FNOSC", 0, 3, "Oscillator selection: 3=POSC with PLL"),
    # DEVCFG2 (Register 28-3)
    (2, "FPLLODIV", 16, 3, "PLL output divider: 0=/1"),
    (2, "UPLLEN", 15, 1, "USB PLL: 1=disabled/bypass, 0=enabled"),
    (2, "UPLLIDIV", 8, 3, "USB PLL input divider: 1=/2"),
    (2, "FPLLMUL", 4, 3, "PLL multiplier: 5=20x"),
    (2, "FPLLIDIV", 0, 3, "PLL input divider: 1=/2"),
    # DEVCFG3 (Register 28-4)
    (3, "FVBUSONIO", 31, 1, "VBUSON pin controlled by USB module"),
    (3, "FUSBIDIO", 30, 1, "USBID pin controlled by USB module"),
    (3, "IOL1WAY", 29, 1, "Peripheral pin select lock"),
    (3, "PMDL1WAY", 28, 1, "Peripheral module disable lock"),
    (3, "FCANIO", 26, 1, "CAN I/O: 1=default"),
    (3, "FETHIO", 25, 1, "Ethernet I/O: 1=default, 0=alternate"),
    (3, "FMIIEN", 24, 1, "Ethernet MII enable: 1=MII, 0=RMII"),
    (3, "FSRSSEL", 16, 3, "Shadow register set priority select"),
)

# Base configuration words per SoC (all reserved bits set to 1). Field values
# can be overridden with --field; Kconfig derives them from enabled features.
# PIC32MX795F512L on the DM320004 starter kit: 80 MHz SYSCLK (HS+PLL,
# 20 MHz PBCLK), USB PLL enabled, RMII on alternate Ethernet pins.
SOC_DEFAULTS = {
    "pic32mx795f512l": (0x7FFFFFFF, 0xFF7FEEDB, 0xFFF879D9, 0x3CFFFFFF),
}
DEFAULT_SOC = "pic32mx795f512l"


class HexError(ValueError):
    """Raised when an Intel HEX file is malformed."""


def hex_record(addr, rtype, data):
    """Encode one Intel HEX record (excluding the newline)."""
    raw = bytes([len(data), (addr >> 8) & 0xFF, addr & 0xFF, rtype]) + data
    return ":" + (raw + bytes([(-sum(raw)) & 0xFF])).hex().upper()


def parse_hex(path):
    """Return a dict of {address: byte} from an Intel HEX file."""
    memory = {}
    upper = 0
    segment = 0
    start_addr = None
    with open(path, "r", encoding="ascii") as handle:
        for lineno, line in enumerate(handle, 1):
            line = line.strip()
            if not line:
                continue
            if not line.startswith(":") or len(line) < 11 or (len(line) - 1) % 2:
                raise HexError(f"{path}:{lineno}: invalid record")
            raw = bytes.fromhex(line[1:])
            count, off_hi, off_lo, rtype = raw[0], raw[1], raw[2], raw[3]
            if len(raw) != count + 5:
                raise HexError(f"{path}:{lineno}: length mismatch")
            if (sum(raw) & 0xFF) != 0:
                raise HexError(f"{path}:{lineno}: bad checksum")
            data = raw[4:4 + count]
            offset = (off_hi << 8) | off_lo
            addr = segment + offset
            if rtype == 0x00:
                for i, value in enumerate(data):
                    full = upper + addr + i
                    if full in memory and memory[full] != value:
                        raise HexError(f"{path}:{lineno}: conflicting data at 0x{full:08X}")
                    memory[full] = value
            elif rtype == 0x01:
                break
            elif rtype == 0x02:
                if count != 2:
                    raise HexError(f"{path}:{lineno}: bad segment record")
                segment = ((data[0] << 8) | data[1]) << 4
            elif rtype == 0x04:
                if count != 2:
                    raise HexError(f"{path}:{lineno}: bad linear address record")
                upper = ((data[0] << 8) | data[1]) << 16
            elif rtype == 0x05:
                if count != 4:
                    raise HexError(f"{path}:{lineno}: bad start address record")
                start_addr = int.from_bytes(data, "big")
            else:
                raise HexError(f"{path}:{lineno}: unsupported record type 0x{rtype:02X}")
    return memory, start_addr


def format_hex(memory, start_addr=None):
    """Serialize a {address: byte} mapping into canonical Intel HEX lines."""
    lines = []
    upper = None
    emitted_until = None
    for addr in sorted(memory):
        if emitted_until is not None and addr < emitted_until:
            continue
        new_upper = (addr >> 16) & 0xFFFF
        if new_upper != upper:
            upper = new_upper
            lines.append(hex_record(0, 0x04, upper.to_bytes(2, "big")))
        chunk = bytearray()
        offset = addr & 0xFFFF
        cursor = addr
        while (cursor in memory and len(chunk) < HEX_LINE_SIZE
               and (cursor >> 16) == upper):
            chunk.append(memory[cursor])
            cursor += 1
        emitted_until = cursor
        lines.append(hex_record(offset, 0x00, bytes(chunk)))
    if start_addr is not None:
        lines.append(hex_record(0, 0x05, start_addr.to_bytes(4, "big")))
    lines.append(":00000001FF")
    return "\n".join(lines) + "\n"


def devcfg_addr(idx):
    """Address of DEVCFG<idx>; registers descend from DEVCFG3 at DEVCFG_BASE."""
    if idx not in range(4):
        raise HexError(f"DEVCFG index out of range: {idx}")
    return DEVCFG_BASE + (3 - idx) * 4


def set_devcfg(memory, words):
    """Write the four DEVCFG words (little-endian) at their addresses."""
    for idx, word in enumerate(words):
        if not 0 <= word <= 0xFFFFFFFF:
            raise HexError(f"DEVCFG{idx} out of range: 0x{word:08X}")
        addr = devcfg_addr(idx)
        for byte_idx, value in enumerate(word.to_bytes(4, "little")):
            memory[addr + byte_idx] = value


def get_devcfg(memory):
    """Read the four DEVCFG words from a memory map, indexed 0..3."""
    words = []
    for idx in range(4):
        addr = devcfg_addr(idx)
        words.append(int.from_bytes(bytes(memory.get(addr + i, 0xFF)
                                          for i in range(4)), "little"))
    return tuple(words)


def describe_devcfg(words):
    """Return a human-readable decoding of the four DEVCFG words."""
    lines = []
    for idx, word in enumerate(words):
        lines.append(f"DEVCFG{idx} = {word:08x}")
        for widx, name, shift, width, desc in DEVCFG_FIELDS:
            if widx != idx:
                continue
            mask = ((1 << width) - 1) << shift
            value = (word & mask) >> shift
            lines.append(f"  {name:<10} = {value:<3} {desc}")
    return "\n".join(lines)


def field_mask(name):
    """Return (word index, mask, shift, width) for a named DEVCFG field."""
    for widx, fname, shift, width, _ in DEVCFG_FIELDS:
        if fname == name:
            return widx, ((1 << width) - 1) << shift, shift, width
    raise HexError(f"unknown DEVCFG field: {name}")


def read_elf_entry(path):
    """Return the e_entry field of a little-endian ELF32 file (stdlib only)."""
    with open(path, "rb") as handle:
        header = handle.read(52)
    if len(header) < 52 or header[:4] != b"\x7fELF" or header[4] != 1 or header[5] != 1:
        raise HexError(f"{path}: not a little-endian ELF32 file")
    return int.from_bytes(header[24:28], "little")


def patch_boot_entry(memory, entry):
    """Patch the lui/ori pair in boot_stub.S to jump to the Zephyr ELF entry."""
    patched = 0
    for addr in sorted(memory):
        if addr + 7 >= BOOT_BASE + BOOT_SIZE:
            continue
        if not all(addr + i in memory for i in range(8)):
            continue
        word = int.from_bytes(bytes(memory[addr + i] for i in range(4)), "little")
        if word == ENTRY_LUI:
            lo = int.from_bytes(bytes(memory[addr + 4 + i] for i in range(4)), "little")
            if lo == ENTRY_ORI:
                hi = (entry >> 16) & 0xFFFF
                low = entry & 0xFFFF
                new_lui = (word & 0xFFFF0000) | hi
                new_ori = (lo & 0xFFFF0000) | low
                for i, value in enumerate(new_lui.to_bytes(4, "little")):
                    memory[addr + i] = value
                for i, value in enumerate(new_ori.to_bytes(4, "little")):
                    memory[addr + 4 + i] = value
                patched += 1
    if patched != 1:
        raise HexError(f"expected one boot_stub entry pattern, found {patched}")
    return entry


def safety_warnings(words):
    """Return warnings for DEVCFG settings that are hard to reverse."""
    warnings = []
    cp, bwp, pwp = (words[0] >> 28) & 1, (words[0] >> 24) & 1, (words[0] >> 12) & 0xFF
    if cp == 0:
        warnings.append("DEVCFG0.CP=0 enables code protection: external flash "
                        "readback/programming is blocked and recovery requires "
                        "a full chip erase")
    if bwp == 0:
        warnings.append("DEVCFG0.BWP=0 disables boot flash writes: the reset "
                        "stub and DEVCFG cannot be updated without a full chip erase")
    if pwp != 0xFF:
        warnings.append(f"DEVCFG0.PWP=0x{pwp:02X} enables program flash write "
                        "protection: part of program flash cannot be reprogrammed")
    return warnings


def apply_field(words, name, value):
    """Set a named DEVCFG bit field, returning a new tuple of words."""
    widx, mask, shift, width = field_mask(name)
    if not 0 <= value < (1 << width):
        raise HexError(f"{name}={value} out of range (0..{(1 << width) - 1})")
    updated = list(words)
    updated[widx] = (updated[widx] & ~mask) | (value << shift)
    return tuple(updated)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("-i", "--input", action="append", default=[],
                        help="Intel HEX input to merge (repeatable)")
    parser.add_argument("-o", "--output", help="write merged Intel HEX here")
    parser.add_argument("--devcfg", action="append", nargs=2, metavar=("N", "WORD"),
                        help="set DEVCFG<N> to WORD (hex with 0x prefix)")
    parser.add_argument("--field", action="append", nargs=2, metavar=("NAME", "VALUE"),
                        help="set a named DEVCFG bit field")
    parser.add_argument("--soc", default=DEFAULT_SOC, choices=sorted(SOC_DEFAULTS),
                        help="SoC whose default DEVCFG words and field layout to use")
    parser.add_argument("--entry-elf", help="patch boot_stub jump target to ELF e_entry")
    parser.add_argument("--allow-lock-bits", action="store_true",
                        help="permit irreversible DEVCFG code/boot write protection bits")
    parser.add_argument("--describe", action="store_true",
                        help="print decoded DEVCFG words")
    args = parser.parse_args(argv)

    try:
        memory = {}
        start_addr = None
        for path in args.input:
            data, start = parse_hex(path)
            for addr, value in data.items():
                if addr in memory and memory[addr] != value:
                    raise HexError(f"conflicting data at 0x{addr:08X} from {path}")
                memory[addr] = value
            if start is not None:
                start_addr = start

        if args.entry_elf:
            entry = read_elf_entry(args.entry_elf)
            patch_boot_entry(memory, entry)
            if args.describe:
                print(f"boot stub entry = 0x{entry:08X}")

        words = (get_devcfg(memory) if devcfg_addr(0) in memory
                 else SOC_DEFAULTS[args.soc])
        for name, value in args.field or []:
            words = apply_field(words, name, int(value, 0))
        for idx_s, word_s in args.devcfg or []:
            idx = int(idx_s, 0)
            if idx not in range(4):
                raise HexError(f"DEVCFG index out of range: {idx}")
            updated = list(words)
            updated[idx] = int(word_s, 0)
            words = tuple(updated)
        set_devcfg(memory, words)

        if args.describe:
            print(describe_devcfg(words))
        warnings = safety_warnings(words)
        for warning in warnings:
            print(f"WARNING: {warning}", file=sys.stderr)
        if warnings and not args.allow_lock_bits:
            print("error: refusing to generate DEVCFG with lock bits; "
                  "pass --allow-lock-bits to override", file=sys.stderr)
            return 2
        if args.output:
            with open(args.output, "w", encoding="ascii") as handle:
                handle.write(format_hex(memory, start_addr))
    except (HexError, OSError, ValueError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
