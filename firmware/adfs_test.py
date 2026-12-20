#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Tests for the ROM-independent FileCore image builder."""

import struct
import tempfile
import unittest
import zipfile
from pathlib import Path

import adfs


class DiscTest(unittest.TestCase):
    def setUp(self):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.archive = Path(d.name) / 'import.zip'
        self.path = Path(d.name) / 'HD4.hdf'

    def test_new_disc(self):
        entries = adfs.Image().write(self.path)
        self.assertEqual(self.path.stat().st_size, 128 * 1024**2)
        self.assertEqual(set(entries), {'Apps', 'Demos', 'Documents', 'Tools', '!Boot'})
        load, _, attrs, data = entries['!Boot']
        self.assertEqual((load >> 8, attrs, data), (0xffffeb, 3, b'Desktop\n'))
        with open(self.path, 'rb') as f:
            f.seek(0xdc0)
            self.assertEqual(f.read(3), bytes((9, 32, 16)))
            f.seek(0xdc7)
            self.assertEqual(f.read(1), b'\x02')
        with self.assertRaises(FileExistsError):
            adfs.Image().write(self.path)
        self.assertEqual(adfs.verify(self.path), entries)

    def test_archives_and_fragments(self):
        # A long file spans two zones. A trailing small file exercises the
        # first ID beginning in a non-zero zone.
        body = bytes(range(251)) * 9500
        with zipfile.ZipFile(self.archive, 'w', compression=zipfile.ZIP_DEFLATED) as z:
            info = zipfile.ZipInfo('bundle/!App/!RunImage')
            info.extra = struct.pack('<HH4sIIII', 0x4341, 20, b'ARC0', 0xfffff856, 531, 7, 0)
            z.writestr(info, body)
            z.writestr('bundle/!App/!Run,feb', b'Run <Obey$Dir>.!RunImage\n')
            z.writestr('bundle/!App/Hello.txt,fff', b'Hello')
            z.writestr('Ignored', b'Not selected')
        image = adfs.Image()
        image.add_zip(self.archive, 'Apps', lambda i: i.filename.partition('/')[2])
        image.add_file('!Boot/!Run', b'Desktop\n', 0xfeb)
        for n in range(77):
            image.add_file(f'Demos/{n:010}', b'')
        entries = image.write(self.path)
        self.assertNotIn('Apps/Ignored', entries)
        self.assertEqual(entries['Apps/!App/!RunImage'], (0xfffff856, 531, 7, body))
        self.assertEqual(entries['Apps/!App/!Run'][0] >> 8, 0xffffeb)
        self.assertEqual(entries['Apps/!App/Hello.txt'][3], b'Hello')
        self.assertIsNone(entries['!Boot'][3])
        self.assertEqual(entries['!Boot/!Run'][3], b'Desktop\n')
        with self.assertRaises(ValueError):
            image.add_file('Demos/Full', b'')
        with self.assertRaises(ValueError):
            image.add_file('apps/!app/!RUN', b'')

    def test_empty_files(self):
        image = adfs.Image()
        image.add_file('Blank1', b'')
        image.add_file('Blank2', b'')
        entries = image.write(self.path)
        for n in ('Blank1', 'Blank2'):
            self.assertEqual(entries[n][3], b'')
        # Check the on-disc indirect addresses independently of verify().
        with open(self.path, 'rb') as f:
            f.seek(adfs.MAP_START * adfs.SECTOR + 2 * adfs.MAP_BYTES)
            directory = f.read(2048)
        for index, name in ((2, b'Blank1'), (3, b'Blank2')):
            offset = 5 + 26 * index
            self.assertEqual(directory[offset:offset+6], name)
            self.assertEqual(directory[offset+22:offset+25], b'\x01\x00\x00')

    def test_refuse_invalid_paths(self):
        for name in ('/host', '../escape', 'a//b', 'elevenchars', 'A:/x'):
            with self.subTest(name=name), self.assertRaises(ValueError):
                adfs.Image().add_file(name, b'')

    def test_detection(self):
        adfs.Image().write(self.path)
        start = adfs.MAP_START * adfs.SECTOR
        for offset in (0xdff, start + 48, start + adfs.MAP_BYTES + 50,
                       start + adfs.MAP_BYTES * 2 + 5):
            with open(self.path, 'r+b') as f:
                f.seek(offset)
                old = f.read(1)
                f.seek(offset)
                f.write(bytes([old[0] ^ 1]))
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                adfs.verify(self.path)
            with open(self.path, 'r+b') as f:
                f.seek(offset)
                f.write(old)


if __name__ == '__main__':
    unittest.main()
