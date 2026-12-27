#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Make and read back an 800 KiB ADFS E floppy for the RISC OS desktop.

python3 icemodes87.py IceModes.mdf IceModes.adf
python3 icemodes87.py --check IceModes.mdf IceModes.adf
python3 icemodes87.py --test

The FDC supplies write protection. Raw ADF has no write-protect bit.
https://www.riscos.com/support/developers/prm/filecore.html
https://riscos.com/support/developers/prm/video.html
"""

import argparse
import struct
from pathlib import Path

import adfs
from adfs import require

SECTOR = 1024
SECTORS = 80 * 2 * 5
SIZE = SECTORS * SECTOR
ROOT = 0x203  # fragment 2, starting at its third sector after both maps
RECORD = struct.pack('<10BHIIH10s28x', 10, 5, 2, 2, 15, 7, 1, 0, 0, 1,
                     32, ROOT, SIZE, 0x8744, b'IceModes  ')
OBEY = b'LoadModeFile <Obey$Dir>.IceModes\nWimpMode X800 Y600 C256\n'
LOW = OBEY.replace(b"X800 Y600", b"X320 Y200")
HELP = """IceModes fuer RISC OS auf dem RiscPC

Oeffne das Diskettenlaufwerk :0 und klicke doppelt auf Modes.
Der Desktop startet mit 800 x 600 Pixeln und 256 Farben.
Doom320 schaltet direkt auf 320 x 200 mit 256 Farben um.
Es startet kein Spiel. Zurueck mit Modes oder mit F12 und dem Befehl
WimpMode X800 Y600 C256
Weitere Modi findest du in der Bildschirmauswahl auf der Symbolleiste.
Welche Farbtiefen zur Wahl stehen, haengt vom freien Videospeicher ab.

Die Modusliste gilt nur fuer diese Sitzung. Fuer die alte Auswahl
starte mit Floppy Empty neu. Die Startdateien bleiben
unveraendert.

Die Diskette ist schreibgeschuetzt. Du kannst Modes und IceModes auch
zusammen in einen Ordner auf einem beschreibbaren Medium kopieren und
Modes von dort starten. Beide Dateien muessen im selben Ordner liegen.
""".encode('ascii')


def files(mdf):
    require(mdf and b'\0' not in mdf, 'Expected non-empty ModeInfo text')
    return [(b'Doom320', 0xfeb, LOW), (b'IceModes', 0xfff, mdf), (b'LiesMich', 0xfff, HELP), (b'Modes', 0xfeb, OBEY)]


def build(mdf):
    disc = bytearray(SIZE)
    zone = bytearray(SECTOR)
    zone[3] = 0xff
    zone[4:64] = RECORD
    # One map bit covers 128 bytes, hence one byte per sector here.
    # Every fragment starts with a 15-bit ID and ends with a stop bit.
    zone[64:68] = b'\x02\0\0\x80'
    sector = 4
    root = adfs.Node(b'$')
    for ident, (name, kind, body) in enumerate(files(mdf), 3):
        n = max(2, (len(body) + SECTOR - 1) // SECTOR)
        require(sector + n <= SECTORS - 2, 'No room for files and final free fragment')
        zone[64 + sector] = ident
        zone[64 + sector + n - 1] = 0x80
        node = adfs.Node(name, body, adfs.file_info(kind))
        node.address = (ident << 8) | int(len(body) < 2 * SECTOR)
        root.children[name.upper()] = node
        disc[sector * SECTOR:sector * SECTOR + len(body)] = body
        sector += n
    struct.pack_into('<H', zone, 1, 0x8000 | ((64 + sector) * 8 - 8))
    zone[64 + SECTORS - 1] = 0x80  # only free fragment, next link zero
    zone[64 + SECTORS] = 1        # map overhang beyond the media
    zone[-1] = 0x80
    zone[0] = adfs.checksum(zone, 4)
    disc[:2 * SECTOR] = zone * 2
    disc[2 * SECTOR:4 * SECTOR] = root.directory(ROOT)
    return disc


def verify(disc, mdf):
    """Resolve the directory and all file addresses from the actual map."""
    require(len(disc) == SIZE, 'Wrong image size')
    zone = disc[:SECTOR]
    require(zone == disc[SECTOR:2 * SECTOR], 'Map copies differ')
    require(zone[0] == adfs.checksum(b'\0' + zone[1:], 4) and zone[3] == 255,
            'Invalid map checksum')
    require(zone[4:64] == RECORD, 'Invalid disc record')
    spans = {}
    cursor = 512
    bits = int.from_bytes(zone, 'little')
    while cursor < SECTOR * 8:
        ident = (bits >> cursor) & 0x7fff
        tail = bits >> (cursor + 15)
        require(tail and ident not in spans, 'Missing or duplicate fragment')
        length = 15 + (tail & -tail).bit_length()
        require(length % 8 == 0, 'Unaligned fragment')
        spans[ident] = ((cursor - 512) * 128, length * 128)
        cursor += length
    require(set(spans) == set(range(7)) and spans.pop(2) == (0, 4096),
            'Unexpected allocations')
    require(spans.pop(1) == (SIZE, (SECTOR - 64) * SECTOR - SIZE), 'Bad map overhang')
    start, size = spans.pop(0)
    require(start + size == SIZE and (bits >> 8) & 0xffff == (0x8000 | (504 + start // 128)),
            'Bad free link')
    directory = disc[2 * SECTOR:4 * SECTOR]
    require(directory[:5] == directory[-6:-1] == b'\0Nick' and
            int.from_bytes(directory[2010:2013], 'little') == ROOT, 'Bad root directory')
    offset = 5
    for name, kind, body in files(mdf):
        leaf, load, execute, length, ref = struct.unpack_from('<10sIIII', directory, offset)
        require(leaf.rstrip(b'\0') == name and (load, execute, ref >> 24) == adfs.file_info(kind),
                'Unexpected file metadata')
        ident = (ref >> 8) & 0xffff
        require(ident in spans and (ref & 255) == int(length < 2048), 'Bad file reference')
        start, size = spans.pop(ident)
        require(length == len(body) and length <= size and disc[start:start + length] == body,
                'Incorrect file contents for ' + name.decode())
        offset += 26
    require(not spans and not directory[offset] and directory[-1] == adfs.dir_check(directory, offset),
            'Invalid directory end or checksum')


def test():
    for length in (1, 1024, 2047, 2048, 2049, 788 * SECTOR):
        body = b'x' * length
        disc = build(body)
        verify(disc, body)
    for index in (0, 1024, 2049, 4095, 4096, 794 * SECTOR, 796 * SECTOR):
        disc[index] ^= 1
        try:
            verify(disc, body)
        except ValueError:
            pass
        else:
            raise AssertionError('Undetected corruption at %d' % index)
        disc[index] ^= 1
    for invalid in (b'', b'\0', body + b'x'):
        try:
            build(invalid)
        except ValueError:
            continue
        raise AssertionError('Invalid input accepted')
    print('PASS: ADFS E maps, directory, file types, sector boundaries and corruption')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--test', action='store_true')
    parser.add_argument('--check', action='store_true', help='only verify an existing image')
    parser.add_argument('mdf', nargs='?', type=Path)
    parser.add_argument('adf', nargs='?', type=Path)
    args = parser.parse_args()
    if args.test:
        return test()
    if not args.mdf or not args.adf:
        parser.error('specify IceModes.mdf and IceModes.adf')
    try:
        mdf = args.mdf.read_bytes()
        if not args.check:
            disc = build(mdf)
            verify(disc, mdf)
            with args.adf.open('xb') as stream:
                stream.write(disc)
            args.adf.chmod(0o444)
        verify(args.adf.read_bytes(), mdf)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(f'PASS: {args.adf} ADFS E 800 KiB, Doom320, IceModes ({len(mdf)} bytes), LiesMich, Modes')


if __name__ == '__main__':
    main()
