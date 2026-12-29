# Copyright (c) 2026 Jonatan R. Fischer
# SPDX-License-Identifier: Apache-2.0
'''Runner for flashing PIC32MX boards via the SKDE on-board debugger (pic32prog).'''

import os
import tempfile

from runners.core import RunnerCaps, ZephyrBinaryRunner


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


def make_physical_hex(zephyr_hex, out_hex):
    '''Convert KSEG0 VMA hex (0x9D00xxxx) to physical (0x1D00xxxx) for pic32prog.

    The boot flash (reset stub and DEVCFG) is left untouched: Microchip's
    original boot code sets up EBASE/Cause and jumps to 0x9D0012C4, where
    Zephyr places its application entry stub.
    '''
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
        elif rtype in (1, 5):
            continue                # EOF/start se reescriben al final
        else:
            lines.append(hex_record(length, (off_hi << 8) | off_lo, rtype, data))
    lines.append(':00000001FF')
    with open(out_hex, 'w') as f:
        f.write('\n'.join(lines) + '\n')


class Pic32SkBinaryRunner(ZephyrBinaryRunner):
    '''Runner front-end for pic32prog with the SKDE adapter.'''

    def __init__(self, cfg, pic32prog='pic32prog', ejtagproxy='ejtagproxy',
                 erase_boot=False):
        super().__init__(cfg)
        self.pic32prog = pic32prog
        self.ejtagproxy = ejtagproxy
        self.erase_boot = erase_boot

    @classmethod
    def name(cls):
        return 'pic32sk'

    @classmethod
    def capabilities(cls):
        return RunnerCaps(commands={'flash', 'debugserver'})

    @classmethod
    def do_create(cls, cfg, args):
        return cls(cfg, args.pic32prog, args.ejtagproxy, args.erase_boot)

    @classmethod
    def do_add_parser(cls, parser):
        parser.add_argument('--pic32prog', default=os.environ.get('PIC32PROG', 'pic32prog'),
                            help='path to pic32prog (SKDE-enabled build)')
        parser.add_argument('--ejtagproxy', default=os.environ.get('EJTAGPROXY', 'ejtagproxy'),
                            help='path to ejtagproxy (SKDE-enabled build)')
        parser.add_argument('--erase-boot', action='store_true',
                            help='erase boot flash and program zephyr_boot.hex')

    def do_run(self, command, **kwargs):
        if command == 'debugserver':
            self.logger.info(f'starting {self.ejtagproxy} on TCP port 2000')
            self.check_call([self.ejtagproxy, '-p', '2000'])
            return
        if self.cfg.hex_file is None:
            raise RuntimeError('CONFIG_BUILD_OUTPUT_HEX=y is required for pic32sk')
        env = os.environ.copy()
        env.pop('PIC32PROG_ERASE_BFM', None)
        with tempfile.TemporaryDirectory() as td:
            boot_hex = os.path.join(os.path.dirname(self.cfg.hex_file),
                                    'zephyr_boot.hex')
            if os.path.exists(boot_hex):
                if self.erase_boot:
                    self.logger.info(f'flashing boot image {boot_hex} via {self.pic32prog}')
                    boot_env = env.copy()
                    boot_env['PIC32PROG_ERASE_BFM'] = '1'
                    self.check_call([self.pic32prog, boot_hex], env=boot_env)
                else:
                    self.logger.info('ignoring boot image %s (pass --erase-boot '
                                     'to program boot flash)', boot_hex)

            phys_hex = os.path.join(td, 'zephyr_phys.hex')
            make_physical_hex(self.cfg.hex_file, phys_hex)
            self.logger.info(f'flashing {self.cfg.hex_file} via {self.pic32prog}')
            self.check_call([self.pic32prog, phys_hex], env=env)
