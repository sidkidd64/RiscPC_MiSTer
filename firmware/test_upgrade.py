#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compare the C copy-only migration with a freshly built VGA disc."""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile

import adfs
import bootdisc


def digest(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').digest()


def fixture(folder, upstream):
    image = adfs.Image()
    if upstream:
        zip_path, root = bootdisc.acquire('UniBoot.zip', folder)
        assert root == '!Boot'
        image.add_zip(zip_path, select=lambda i: i.filename if i.filename.startswith('!Boot/') else None)
    else:
        for leaf, cmd in bootdisc.MODES.items():
            first = b'L' if leaf == 'VRAM' else b'|'
            image.add_file(bootdisc.PROFILE + leaf, first + bootdisc.MONITOR[1:] + cmd, 0xfeb)
    # User documents and edited modes must survive even if their text matches.
    image.add_file('Documents/VRAM', bootdisc.MONITOR + bootdisc.MODES['VRAM'], 0xfeb)
    if not upstream:
        image.add_file('!Boot/Choices/Boot/PreDesk/Configure/VRAM', b'WimpMode 25\n', 0xfeb)
    return image


def test(command, folder, upstream):
    old, new, ref = [folder / f'{n}.hdf' for n in ('old', 'new', 'ref')]
    image = fixture(folder, upstream)
    image.write(old)
    original = digest(old)
    assert len(bootdisc.mode28(image)) == 2
    image.write(ref)
    expected = digest(ref)
    assert original != expected

    def upgrade(a, b, success):
        p = subprocess.run(command + ['--upgrade-ide', str(a), str(b)], timeout=120)
        assert p.returncode == (0 if success else 1), p.returncode

    upgrade(old, new, True)
    upgrade(old, new, False)
    upgrade(new, folder/'again.hdf', False)
    assert not (folder/'again.hdf').exists()
    assert digest(old) == original and digest(new) == expected
    assert adfs.verify(new) == adfs.verify(ref)
    print('PASS: Mode 28 migration, all 128 MiB identical to fresh build, original and existing copies protected')


if __name__ == '__main__':
    args = sys.argv[1:]
    upstream = args[:1] == ['--upstream']
    with tempfile.TemporaryDirectory() as tmp:
        test(args[int(upstream):], Path(tmp), upstream)
