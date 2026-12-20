#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the desktop boot and video publisher using a synthetic ARM guest."""
from pathlib import Path
import subprocess
import sys
import tempfile

from test_desktop import fixture


def main(command):
    if not command:
        raise SystemExit('Usage: test_hdmi.py [qemu-arm -cpu cortex-a9] icebird-desktop')
    with tempfile.TemporaryDirectory() as work:
        rom = Path(work) / 'guest.img'
        rom.write_bytes(fixture(hdmi=True))
        proc = subprocess.run(command + ['--simulate', str(rom)], timeout=210,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    print(proc.stdout, end='')
    proc.check_returncode()
    pos = 0
    for event in ('Desktop prompt matched', 'Desktop Return read', 'Desktop sequence read',
                  'Wimp_Initialise first call', 'Wimp_Poll first call',
                  'Wimp_PollIdle first call', 'PASS: simulated link'):
        start = proc.stdout.find(event, pos)
        if start < 0:
            raise SystemExit('Missing or out-of-order event: ' + event)
        pos = start + len(event)
    print('PASS: synthetic guest prompt, keyboard IRQs, Wimp SWIs and video transfer')


if __name__ == '__main__':
    main(sys.argv[1:])
