#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Create fresh 128 MiB FileCore hard discs for the RiscPC IDE controller.

The verifier targets this generator's initial layout. It is not a general
filesystem repair tool. No host files are extracted from input archives.

Layout: RISC OS PRM, vol. 2, FileCore (new maps and new directories)
https://www.riscos.com/support/developers/prm/filecore.html
For the actual directory tail checksum see also Linux fs/adfs/dir_f.c.
"""

import argparse
import re
import struct
import zipfile
from pathlib import Path

SECTOR = 512
SECTORS = 512 * 16 * 32  # CHS
SIZE = SECTORS * SECTOR
ID_BITS = 15
MIN_FRAG = ID_BITS + 1
ZONE = SECTOR * 8 - 32   # one map bit per sector, 4-byte map block header
DR_BITS = 60 * 8
NZONES = (SECTORS + DR_BITS + ZONE - 1) // ZONE
MIDDLE = NZONES // 2
MAP_START = MIDDLE * ZONE - DR_BITS
MAP_BYTES = NZONES * SECTOR
ROOT = 2 << 8 | (2 * NZONES + 1)   # shared object, sector numbers start at 1
DIR_BYTES = 2048
BOOT = 0xc00
DIR = 8


def require(ok, message):
    if not ok:
        raise ValueError(message)


def checksum(data, size):
    """Add LE units from high to low with carry, then XOR the result bytes."""
    total = 0
    width = 8 * size
    mask = (1 << width) - 1
    for i in range(len(data) - size, -1, -size):
        total = (total & mask) + (total >> width) + int.from_bytes(data[i:i+size], 'little')
    return fold(total & mask)


def fold(word):
    return (word ^ (word >> 8) ^ (word >> 16) ^ (word >> 24)) & 255


def dir_check(data, end):
    # FileCore checks whole words of the header and entries, then the
    # leftover bytes, then nine words starting at 2008 (not 2007).
    state = 0
    for start, stop, step in [(0, end & ~3, 4), (end & ~3, end, 1), (2008, 2044, 4)]:
        for i in range(start, stop, step):
            state = (state >> 13 | (state << 19) & 0xffffffff) ^ int.from_bytes(data[i:i+step], 'little')
    return fold(state)


def disc_record(name, data_only=False):
    record = bytearray(60)
    # The transfer disc can be mounted alongside the boot volume. Give
    # it a different disc ID and boot option 0 (no action).
    struct.pack_into('<10BHIIH10s', record, 0,
                     9, 32, 16, 0, ID_BITS, 9, 0, 0 if data_only else 2, 0, NZONES,
                     32, ROOT, SIZE, 0x4547 if data_only else 0x5243, name.ljust(10, b' '))
    return record


def boot_block(record):
    data = bytearray(SECTOR)
    struct.pack_into('<I', data, 0, 0x20000000)  # empty defect list
    data[0x1c0:0x1fc] = record
    data[511] = checksum(data[:511], 1)
    return data


class Allocation:
    """Sequential allocation. One terminal free fragment per non-full zone."""

    def __init__(self):
        self.zones = [[] for _ in range(NZONES)]
        self.zones[0].append((2, MIN_FRAG))  # includes the boot block
        self.zones[MIDDLE].append((2, 2 * NZONES + DIR_BYTES // SECTOR))
        self.current = 0

    def available(self):
        start = max(0, self.current * ZONE - DR_BITS)
        stop = min(SECTORS, (self.current + 1) * ZONE - DR_BITS)
        return stop - start - sum(n for _, n in self.zones[self.current])

    def allocate(self, length):
        # FileCore31 represents every empty file by indirect address 1.
        # It has no object in the map, even if other files are also empty.
        if length == 0:
            return 1, []
        # The search for this fragment starts in its first zone. Never
        # split a fragment into pieces smaller than the id + stop bit.
        remaining = max(MIN_FRAG, (length + SECTOR - 1) // SECTOR)
        ident = None
        extents = []
        while remaining > 0:
            while self.current < NZONES and not self.available():
                self.current += 1
            require(self.current < NZONES, 'Image full (128 MiB)')
            zone = self.zones[self.current]
            if ident is None:
                base = self.current * (ZONE // MIN_FRAG)
                ident = base + len(zone) + (2 if not self.current else 0)
            available = self.available()
            n = min(max(MIN_FRAG, remaining), available)
            if available - n < MIN_FRAG:
                n = available
            end = min(SECTORS, (self.current + 1) * ZONE - DR_BITS)
            extents.append((end - available, n))
            zone.append((ident, n))
            remaining -= n
        return (ident << 8) | int(length < MIN_FRAG * SECTOR), extents

    def build(self, record):
        sectors = bytearray()
        for index, zone in enumerate(self.zones):
            block = bytearray(SECTOR)
            if index == 0:
                block[4:64] = record
                block[3] = 0xff  # XOR across all CrossChecks is 0xff
            cursor = 512 if index == 0 else 32
            overhang = max(0, (index + 1) * ZONE - DR_BITS - SECTORS)
            free = SECTOR * 8 - cursor - sum(n for _, n in zone) - overhang
            link = 0
            bits = int.from_bytes(block, 'little')
            for ident, n in zone + [(0, free), (1, overhang)]:
                if n == 0:
                    continue
                require(n >= MIN_FRAG and 0 <= ident < (1 << ID_BITS), 'Invalid fragment')
                if ident == 0:
                    link = cursor - 8
                bits |= ident << cursor | 1 << (cursor + n - 1)
                cursor += n
            bits |= (0x8000 | link) << 8
            block = bytearray(bits.to_bytes(SECTOR, 'little'))
            block[0] = checksum(block, 4)
            sectors.extend(block)
        return sectors


def encoded(name):
    # In a RISC OS ZIP, '/' is a path separator and '.' in a leaf is '/'.
    value = name.replace('.', '/').replace(' ', '\xa0').encode('latin-1')
    require(name not in ('.', '..') and 1 <= len(value) <= 10 and
            not any(c < 33 or c in b'$%&*#@"|^:\\' for c in value),
            'Invalid RISC OS 3 leaf name (max. 10 bytes): ' + repr(name))
    return value


def file_info(filetype):
    # Reproducible timestamp, centiseconds from 1900 to 2025-01-01 UTC.
    stamp = 394467840000
    return (0xfff00000 | filetype << 8 | stamp >> 32, stamp & 0xffffffff, 3)


def arc0(extra):
    while len(extra) >= 4:
        tag, size = struct.unpack_from('<HH', extra)
        block = extra[4:4+size]
        if tag == 0x4341 and block.startswith(b'ARC0'):
            require(len(block) >= 16, 'Truncated SparkFS metadata')
            return struct.unpack_from('<III', block, 4)
        extra = extra[4+size:]
    return None


class Node:
    def __init__(self, name, data=None, meta=None):
        self.name = name
        self.data = data
        self.children = {}
        self.length = DIR_BYTES if data is None else len(data)
        self.meta = meta or file_info(0xffd)
        self.address = None
        self.extents = []

    def directory(self, parent):
        block = bytearray(DIR_BYTES)
        block[:5] = block[2042:2047] = b'\x00Nick'
        cursor = 5
        for key in sorted(self.children):
            child = self.children[key]
            load, execute, attrs = child.meta
            flags = (attrs & 0x37) | (DIR if child.data is None else 0)
            struct.pack_into('<10sIIII', block, cursor, child.name, load, execute,
                             child.length, child.address | (flags << 24))
            cursor += 26
        struct.pack_into('<3s19s10s', block, 2010, parent.to_bytes(3, 'little'), self.name, self.name)
        block[2047] = dir_check(block, cursor)
        return block


class Image:
    def __init__(self, name='Icebird', *, data_only=False):
        self.data_only = data_only
        self.name = encoded(name)
        require(len(self.name) >= 2, 'Disc name too short')
        self.root = Node(b'$')
        self.root.address = ROOT
        self.root.extents = [(MAP_START + 2 * NZONES, DIR_BYTES // SECTOR)]
        self.payload = 0
        if not data_only:
            for folder in ('Apps', 'Tools', 'Demos', 'Documents'):
                self.mkdir(folder)

    def _insert(self, path, data, meta):
        parts = path.split('/')
        require(len(parts) <= 64, 'Too many components: ' + path)
        node = self.root
        for i, part in enumerate(parts):
            name = encoded(part)
            key = name.upper()
            last = i == len(parts) - 1
            if key in node.children:
                node = node.children[key]
                require(node.data is None and (not last or data is None), 'Duplicate path: ' + path)
                if last and meta:
                    node.meta = meta
            else:
                require(len(node.children) < 77, 'RISC OS 3 directory full: ' + path)
                child = Node(name, data if last else None, meta if last else None)
                node.children[key] = child
                node = child
        self.payload += node.length if data is not None else 0
        require(self.payload <= SIZE, 'Payload exceeds disc capacity')

    def mkdir(self, path):
        self._insert(path, None, None)

    def add_file(self, path, data, filetype=0xfff):
        require(0 <= filetype <= 0xfff, 'Invalid file type')
        self._insert(path, bytes(data), file_info(filetype))

    def add_zip(self, path, dest='', select=None):
        """select(info) may return a replacement ZIP path or None to skip."""
        with zipfile.ZipFile(path) as archive:
            for info in archive.infolist():
                name = select(info) if select else info.filename
                if not name:
                    continue
                name = name.rstrip('/')
                require(name and not name.startswith('/'), 'Invalid archive path')
                meta = arc0(info.extra)
                # Spark's original single-byte names use Acorn Latin-1.
                # zipfile defaults to DOS CP437 if bit 11 is absent.
                if meta and not info.flag_bits & 0x800:
                    name = name.encode('cp437').decode('latin-1')
                name = dest + '/' + name if dest else name
                if info.is_dir():
                    self._insert(name, None, meta)
                    continue
                require(0 <= info.file_size <= SIZE - self.payload, 'ZIP exceeds disc capacity')
                match = re.search(r',([0-9a-fA-F]{3})$', name)
                if match:
                    name = name[:-4]
                    meta = meta or file_info(int(match[1], 16))
                data = archive.read(info)
                self._insert(name, data, meta)

    def write(self, path):
        if not self.data_only and b'!BOOT' not in self.root.children:
            self.add_file('!Boot', b'Desktop\n', 0xfeb)
        alloc = Allocation()
        nodes = [(self.root, self.root, '')]
        for parent, _, prefix in nodes:
            for key in sorted(parent.children):
                node = parent.children[key]
                node.address, node.extents = alloc.allocate(node.length)
                leaf = node.name.decode('latin-1').replace('/', '.')
                nodes.append((node, parent, prefix + '/' + leaf if prefix else leaf))
        record = disc_record(self.name, self.data_only)
        zones = alloc.build(record)
        with open(path, 'xb') as stream:
            stream.truncate(SIZE)
            stream.seek(BOOT)
            stream.write(boot_block(record))
            stream.seek(MAP_START * SECTOR)
            stream.write(zones * 2)
            for node, parent, _ in nodes:
                data = node.directory(parent.address) if node.data is None else node.data
                pos = 0
                for sector, count in node.extents:
                    stream.seek(sector * SECTOR)
                    stream.write(data[pos:pos + count * SECTOR])
                    pos += count * SECTOR
        files = verify(path)
        require(len(files) == len(nodes) - 1, 'Object count mismatch')
        for node, _, name in nodes[1:]:
            require(files[name][3] == node.data and files[name][:2] == node.meta[:2],
                    'Readback mismatch: ' + name)
        return files


def verify(path):
    """Read back a new image from its boot block, maps and directory entries."""
    require(Path(path).stat().st_size == SIZE, 'Unexpected image size')
    entries = {}
    with open(path, 'rb') as stream:
        def read(offset, length):
            stream.seek(offset)
            data = stream.read(length)
            require(len(data) == length, 'Short read')
            return data

        boot = read(BOOT, SECTOR)
        record = boot[0x1c0:0x1fc]
        require(checksum(boot[:-1], 1) == boot[-1] and
                record == disc_record(record[22:32], data_only=record[7] == 0),
                'Invalid boot block or geometry')
        start = MAP_START * SECTOR
        zones = read(start, MAP_BYTES)
        require(zones == read(start + MAP_BYTES, MAP_BYTES) and zones[4:64] == record,
                'Map copies or disc records differ')
        objects = {}
        cross = 0
        sector = 0
        for number in range(NZONES):
            block = zones[number*SECTOR:(number+1)*SECTOR]
            require(block[0] == checksum(b'\0' + block[1:], 4), 'Bad zone checksum')
            cross ^= block[3]
            bits = int.from_bytes(block, 'little')
            first_free = ((bits >> 8) & 0x7fff) + 8
            index = 512 if number == 0 else 32
            while index < SECTOR * 8:
                ident = (bits >> index) & 0x7fff
                tail = bits >> (index + ID_BITS)
                require(tail, 'Missing fragment end')
                n = ID_BITS + (tail & -tail).bit_length()
                if not ident:
                    require(index == first_free, 'Bad free link')
                    first_free = 8
                elif ident == 1:
                    require(sector == SECTORS, 'Unexpected defect')
                else:
                    require(sector + n <= SECTORS, 'Allocation outside disc')
                    objects.setdefault(ident, []).append((sector, n))
                index += n
                sector += n
            require(first_free == 8, 'Dangling free link')
        require(cross == 255 and sector == NZONES * ZONE - DR_BITS, 'Incomplete map')
        require(objects.get(2) == [(0, MIN_FRAG), (MAP_START, 2 * NZONES + 4)],
                'Boot block or root allocation invalid')

        def contents(address, length):
            if length == 0:
                require(address == 1, 'Invalid empty file address')
                return b''
            ident = address >> 8
            require(ident in objects, 'Missing or duplicate fragment')
            extents = objects.pop(ident)
            zone = MIDDLE if ident == 2 else ident // (ZONE // MIN_FRAG)
            start = max(0, zone * ZONE - DR_BITS)
            extents.sort(key=lambda e: (e[0] - start) % SECTORS)
            data = b''.join(read(s * SECTOR, n * SECTOR) for s, n in extents)
            offset = max(0, (address & 255) - 1) * SECTOR
            require(offset + length <= len(data), 'Short allocation')
            return data[offset:offset+length]

        pending = [('', ROOT, ROOT)]
        while pending:
            prefix, address, parent = pending.pop()
            data = contents(address, DIR_BYTES)
            require(data[1:5] == b'Nick' and data[:5] == data[-6:-1] and
                    int.from_bytes(data[2010:2013], 'little') == parent, 'Directory structure')
            prev = b''
            cursor = 5
            while cursor < 2007 and data[cursor]:
                leaf, load, execute, length, ref = struct.unpack_from('<10sIIII', data, cursor)
                leaf = leaf.rstrip(b'\0')
                require(prev < leaf.upper(), 'Unsorted directory')
                prev = leaf.upper()
                name = prefix + leaf.decode('latin-1').replace('/', '.')
                attrs, child = ref >> 24, ref & 0xffffff
                if attrs & DIR:
                    require(length == DIR_BYTES, 'Bad directory size')
                    pending.append((name + '/', child, address))
                    body = None
                else:
                    body = contents(child, length)
                entries[name] = load, execute, attrs, body
                cursor += 26
            require(data[cursor] == 0 and data[-1] == dir_check(data, cursor), 'Directory checksum')
        require(not objects, 'Unreferenced objects')
    return entries


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument('--output', metavar='NEW_IMAGE')
    action.add_argument('--check', metavar='FRESH_IMAGE')
    parser.add_argument('--name', default='Icebird')
    for folder in ('root', 'apps', 'tools'):
        parser.add_argument('--' + folder, action='append', metavar='ZIP', default=[])
    args = parser.parse_args()
    if args.check:
        files = verify(args.check)
    else:
        image = Image(args.name)
        for folder, archives in (('', args.root), ('Apps', args.apps), ('Tools', args.tools)):
            for archive in archives:
                image.add_zip(archive, folder)
        files = image.write(args.output)
    print(f'PASS: ADFS 128 MiB, boot block, both maps, {NZONES} zones, {len(files)} objects')
    for name in sorted(files):
        if '/' not in name:
            print('  $.' + name)


if __name__ == '__main__':
    main()
