#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Test the actual ARM image copier offline. Optional --uniboot path for a local archive."""
import fcntl
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

import adfs


HOOK = '!Boot/RO370Hook/Boot/Desktop'
UTILITY = '!Boot/Utils/AddToRMA'
MARKER = b'| This line turns the hourglass off at the end of the boot sequence:\n'
LINE = b'/Boot:Utils.AddToRMA 132\n'
REPLACEMENT = (LINE + b'|').ljust(len(MARKER)-1) + b'\n'


def digest(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').digest()


def fixture(override='', custom=False, uniboot=None):
    image = adfs.Image()
    if uniboot:
        import archives
        import bootdisc
        assert digest(uniboot).hex() == archives.EXPECTED['UniBoot.zip']
        image.add_zip(uniboot, select=lambda i: i.filename if i.filename.startswith('!Boot/') else None)
        assert len(bootdisc.mode28(image)) == 2
    else:
        # Only the required instruction markers, no executable utility.
        dummy = bytearray(148)
        struct.pack_into('<I', dummy, 8, 0xef020021)
        struct.pack_into('<III', dummy, 20, 0xe3a00001, 0xe1a01502, 0xef02002a)
        image.add_file(UTILITY, dummy, 0xffc)
        desktop = b'|'.ljust(1190) + b'\n' + MARKER + b'/Boot:Library.HOff\n'
        desktop = desktop.ljust(1713)
        image.add_file(HOOK, desktop, 0xfea)
        image.add_file('Documents/Desktop', desktop, 0xfea)
        if override:
            image.add_file(f'!Boot/{override}/Boot/Desktop', b'|custom\n' if custom else desktop, 0xfea)
    return image


def test(command, folder, archive):
    src, dst = folder/'source.hdf', folder/'new.hdf'
    def run(target=dst, source=src, success=False):
        with source.open('rb') as f:
            p = subprocess.run(command + [str(target)], stdin=f, capture_output=True, timeout=120)
        assert p.returncode == (0 if success else 1), (p.returncode, p.stdout, p.stderr)

    # Real script contract: the parent holds an exclusive lock on the same
    # open file description inherited by auto71 via stdin.
    for override in ('', 'Choices', 'SiteHook') if not archive else ('',):
        selected = f'!Boot/{override}/Boot/Desktop' if override else HOOK
        files = fixture(override, uniboot=archive).write(src)
        before = digest(src)
        link = folder/'link.hdf'
        link.symlink_to(src)
        run(link)
        run(src)
        link.unlink()
        with src.open('rb') as f:
            fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
            run()
            assert not dst.exists()
            p = subprocess.run(command + [str(dst)], stdin=f, timeout=120)
            assert p.returncode == 0
        assert digest(src) == before
        load, execute, attrs, original = files[selected]
        assert original.count(MARKER) == 1
        files[selected] = load, execute, attrs, original.replace(MARKER, REPLACEMENT)
        assert adfs.verify(dst) == files
        # A complete readback including padding and all FileCore metadata
        # must show exactly one edit in the correct script.
        differences = 0
        with src.open('rb') as a, dst.open('rb') as b:
            while left := a.read(1 << 20):
                right = b.read(len(left))
                if left != right:
                    start = next(i for i, pair in enumerate(zip(left, right)) if pair[0] != pair[1])
                    assert left.startswith(MARKER, start)
                    assert right == left[:start] + REPLACEMENT + left[start + len(MARKER):]
                    differences += 1
            assert differences == 1 and not b.read(1)
        run(target=folder/'again.hdf', source=dst)
        assert not (folder/'again.hdf').exists()
        src.unlink()
        dst.unlink()
    if not archive:
        fixture('Choices', custom=True).write(src)
        run()
        assert not dst.exists()
        src.unlink()
        invalid = fixture()
        utility = invalid.root.children[b'!BOOT'].children[b'UTILS'].children[b'ADDTORMA']
        utility.data = bytes(148)
        invalid.write(src)
        run()
        assert not dst.exists()
        src.unlink()
        fixture().write(src)
        with src.open('r+b') as f:
            f.seek(adfs.MAP_START*512)
            f.write(bytes(512))
        run()
        assert not dst.exists()
        src.write_bytes(b'Not a FileCore volume')
        run()
        assert not dst.exists()
    print('PASS: Auto-RMA copy, guest command placement, source and destination protection, FileCore readback')


if __name__ == '__main__':
    args = sys.argv[1:]
    archive = None
    if args[:1] == ['--uniboot']:
        archive, args = Path(args[1]), args[2:]
    with tempfile.TemporaryDirectory() as temp:
        test(args, Path(temp), archive)
