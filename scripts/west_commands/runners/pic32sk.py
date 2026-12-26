# Copyright (c) 2026 Jonatan R. Fischer
# SPDX-License-Identifier: Apache-2.0
'''Runner for flashing PIC32MX boards via the SKDE on-board debugger (pic32prog).'''

import os
import subprocess
import tempfile

from runners.core import RunnerCaps, ZephyrBinaryRunner

# Default DEVCFG0..3 for the PIC32 Ethernet Starter Kit (DM320004),
# 8 MHz crystal with PLL -> 80 MHz SYSCLK.
DEFAULT_DEVCFG = bytes.fromhex('ffffff3f d9fff8ff dbee7fff ffffff3f'.replace(' ', ''))

# lui $26,0x9d00 ; addiu $26,$26,0x10 ; jr $26 ; nop  -> jump to 0x9D000010
DEFAULT_RESET_STUB = bytes.fromhex('3c1a9d00 275a0010 03400008 00000000'.replace(' ', ''))


def hex_record(length, offset, rtype, data):
    raw = bytes([length, (offset >> 8) & 0xFF, offset & 0xFF, rtype]) + data
    return ':' + (raw + bytes([(-sum(raw)) & 0xFF])).hex().upper()


def parse_hex(path):
    records = []
    with open(path, 'r') as f:
        for line in f:
            line = line.strip()
            if line.startswith(':'):
                records.append(bytes.fromhex(line[1:]))
    return records


def make_physical_hex(zephyr_hex, out_hex, devcfg, reset_stub):
    '''Convert KSEG0 VMA hex to physical addresses and append boot stub + DEVCFG.'''
    lines = []
    for raw in parse_hex(zephyr_hex):
        length, off_hi, off_lo, rtype = raw[0], raw[1], raw[2], raw[3]
        data = raw[4:4 + length]
        if rtype == 4 and len(data) == 2:
            high = (data[0] << 8) | data[1]
            if high == 0x9D00:
                high = 0x1D00
            elif high == 0xBF80:
                continue
            lines.append(hex_record(2, 0, 4, bytes([high >> 8, high & 0xFF])))
        elif rtype == 5:
            continue
        else:
            lines.append(hex_record(length, (off_hi << 8) | off_lo, rtype, data))

    lines.append(hex_record(2, 0, 4, bytes([0x1F, 0xC0])))
    lines.append(hex_record(16, 0x0000, 0, reset_stub))
    lines.append(hex_record(16, 0x2FF0, 0, devcfg))
    with open(out_hex, 'w') as f:
        f.write('\n'.join(lines) + '\n')


class Pic32SkBinaryRunner(ZephyrBinaryRunner):
    '''Runner front-end for pic32prog with the SKDE adapter.'''

    def __init__(self, cfg, pic32prog='pic32prog', ejtagproxy='ejtagproxy',
                 devcfg=DEFAULT_DEVCFG, reset_stub=DEFAULT_RESET_STUB):
        super().__init__(cfg)
        self.pic32prog = pic32prog
        self.ejtagproxy = ejtagproxy
        self.devcfg = devcfg
        self.reset_stub = reset_stub

    @classmethod
    def name(cls):
        return 'pic32sk'

    @classmethod
    def capabilities(cls):
        return RunnerCaps(commands={'flash', 'debugserver'})

    @classmethod
    def do_create(cls, cfg, args):
        devcfg = (bytes.fromhex(args.devcfg.replace(' ', ''))
                  if args.devcfg else DEFAULT_DEVCFG)
        if len(devcfg) != 16:
            raise ValueError('--devcfg must be 16 bytes (DEVCFG0..3)')
        return cls(cfg, args.pic32prog, args.ejtagproxy, devcfg)

    @classmethod
    def do_add_parser(cls, parser):
        parser.add_argument('--pic32prog', default=os.environ.get('PIC32PROG', 'pic32prog'),
                            help='path to pic32prog (SKDE-enabled build)')
        parser.add_argument('--ejtagproxy', default=os.environ.get('EJTAGPROXY', 'ejtagproxy'),
                            help='path to ejtagproxy (SKDE-enabled build)')
        parser.add_argument('--devcfg', help='DEVCFG0..3 as 32 hex chars (little-endian bytes)')

    def do_run(self, command, **kwargs):
        if command == 'debugserver':
            self.logger.info(f'starting {self.ejtagproxy} on TCP port 2000')
            self.check_call([self.ejtagproxy, '-p', '2000'])
            return
        if self.cfg.hex_file is None:
            raise RuntimeError('CONFIG_BUILD_OUTPUT_HEX=y is required for pic32sk')
        with tempfile.TemporaryDirectory() as td:
            phys_hex = os.path.join(td, 'zephyr_phys.hex')
            make_physical_hex(self.cfg.hex_file, phys_hex,
                              self.devcfg, self.reset_stub)
            self.logger.info(f'flashing {self.cfg.hex_file} via {self.pic32prog}')
            self.check_call([self.pic32prog, phys_hex])
