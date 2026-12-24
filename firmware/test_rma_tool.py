#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Verify the guest tool on disc, then run its bytes on the test CPU."""
import subprocess
import sys
import tempfile
from pathlib import Path

import adfs
import rma_tool


def main(command):
    with tempfile.TemporaryDirectory() as work:
        path = Path(work) / 'RMA70.hdf'
        rma_tool.create(path)
        try:
            rma_tool.create(path)
        except FileExistsError:
            pass
        else:
            raise AssertionError('Replaced an existing hard disc')
        with path.open('rb') as f:
            f.seek(adfs.BOOT+0x1c0)
            assert f.read(60) == adfs.disc_record(b'RMA70', data_only=True)
        files = adfs.verify(path)
        assert set(files) == {'!RMAReady', '!RMAReady/!Run', '!RMAReady/!RunImage'}
        assert files['!RMAReady/!Run'] == (*adfs.file_info(0xfeb), b'Run <Obey$Dir>.!RunImage\n')
        image = files['!RMAReady/!RunImage']
        assert image[:3] == adfs.file_info(0xff8)
        prog = Path(work) / 'runimage'
        prog.write_bytes(image[3])
        subprocess.run([*command, str(prog)], check=True)
        print('PASS: non-bootable, exclusive FileCore image with !RMAReady')


if __name__ == '__main__':
    if len(sys.argv) < 2:
        sys.exit('Usage: test_rma_tool.py [qemu-arm -cpu cortex-a9] ./test_rma_tool')
    main(sys.argv[1:])
