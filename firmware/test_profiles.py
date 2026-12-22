#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Cold-start profile checks with synthetic headers only."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from test_vga import fixture


def run(cmd, cpu, ram, args, expected, ok=True):
    env = dict(os.environ, RISCPC_CPU=cpu, RISCPC_RAM_MB=ram)
    p = subprocess.run(cmd + args, env=env, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True, timeout=90)
    if (p.returncode == 0) != ok or p.returncode < 0 or expected not in p.stdout:
        raise SystemExit(f'Unexpected profile outcome {cpu} {ram} {args}\n{p.stdout[-800:]}')


def main(cmd):
    with tempfile.TemporaryDirectory() as work:
        rom = Path(work) / 'fixture.rom'
        rom.write_bytes(fixture(240, 352, 32))
        check = ['--check-profile', str(rom)]
        for model, tag in [('SA110', 'SA-110'), ('ARM610', 'ARM610'), ('ARM710', 'ARM710')]:
            run(cmd, model, '128', check, 'Profile ' + tag)
            run(cmd, model, '128', ['--simulate-vga', str(rom)], 'Wimp_PollIdle first call')
        run(cmd, 'SA110', '256', check, 'Recognised RISC OS 3.70', False)
        run(cmd, 'ARM610', '128', ['--decoded', '--selftest'], 'reference decoder', False)
        run(cmd, 'ARM710', '128', ['--benchmark'], 'requires RISCPC_CPU', False)
        run(cmd, 'ARM810', '128', check, 'RISCPC_CPU must be', False)
        run(cmd, 'SA110', '192', [str(rom)], 'RISCPC_RAM_MB must be', False)
        rom.write_bytes(bytes(4 << 20))
        run(cmd, 'SA110', '256', check, '256 MiB RAM')
        print('PASS: profile preflight, known 3.70/256 rejection, three CPU paths, invalid settings')


if __name__ == '__main__':
    main(sys.argv[1:])
