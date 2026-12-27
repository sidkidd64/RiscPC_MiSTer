#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build a read-only RISC OS data volume for testing IceModes via IDE :5.

python3 -B mdf_hdf87.py PATH_TO_ARM_SOURCES/firmware IceModes.hdf
python3 -B mdf_hdf87.py --check PATH_TO_ARM_SOURCES/firmware IceModes.hdf

Requires the extracted Icebird 87 ARM sources. Never overwrites an image.
"""

import argparse
import hashlib
from pathlib import Path
import sys


HELP = b"""IceModes fuer RISC OS auf dem RiscPC

Modes87 ist eine schreibgeschuetzte Datenplatte fuer Laufwerk :5.
Die Systemplatte bleibt auf :4. Das Image eignet sich zum Testen
der Bildschirmmodi ohne Diskettenlaufwerk. Es belegt den Platz von
RPC-JASDOOM auf :5. Fuer beide zugleich verwende IceModes.adf auf :0
und die eigene RPC-JASDOOM.HDF auf :5.

Oeffne Modes87 auf :5. Ein Doppelklick auf Modes laedt die Modusliste
und schaltet auf 800 x 600 mit 256 Farben. Doom320 waehlt direkt
320 x 200 mit 256 Farben. Es startet kein Spiel. Zurueck mit Modes.

Die weiteren Modi stehen in der Bildschirmauswahl auf der Symbolleiste.
Die verfuegbaren Farbtiefen haengen vom Modus und vom Videospeicher ab.
Die Auswahl gilt fuer diese Sitzung. Ein Neustart ohne IceModes stellt
die bisherige Auswahl wieder her.

Win+F12 oeffnet das MiSTer-OSD. Hinweise zur Kommandozeile von RISC OS
findest du im Handbuch. Der Befehl fuer die Rueckkehr zum Desktopmodus
nach dem Laden der Modusliste lautet WimpMode X800 Y600 C256.
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true', help='verify an existing fresh image')
    parser.add_argument('firmware', type=Path)
    parser.add_argument('hdf', type=Path)
    args = parser.parse_args()
    base = args.firmware.resolve()
    for leaf in ('adfs.py', 'icemodes87.py', 'IceModes.mdf'):
        if not (base / leaf).is_file():
            parser.error('missing ' + str(base / leaf))
    sys.path.insert(0, str(base))
    import adfs
    import icemodes87

    try:
        mdf = (base / 'IceModes.mdf').read_bytes()
        entries = {name.decode('ascii'): (kind, HELP if name == b'LiesMich' else body)
                   for name, kind, body in icemodes87.files(mdf)}
        adfs.require(set(entries) == {'Doom320', 'IceModes', 'LiesMich', 'Modes'},
                     'unexpected IceModes file list')
        for leaf, w, h in [('Modes', 800, 600), ('Doom320', 320, 200)]:
            adfs.require(f'x_res:{w}\ny_res:{h}\n'.encode() in mdf,
                         'missing resolution for ' + leaf)
            command = f'LoadModeFile <Obey$Dir>.IceModes\nWimpMode X{w} Y{h} C256\n'
            adfs.require(entries[leaf] == (0xfeb, command.encode()), 'bad command ' + leaf)
        if not args.check:
            disc = adfs.Image('Modes87', data_only=True)
            for name, (kind, body) in entries.items():
                disc.add_file(name, body, kind)
            disc.write(args.hdf)
        actual = adfs.verify(args.hdf)
        expected = {name: (*adfs.file_info(kind), body)
                    for name, (kind, body) in entries.items()}
        adfs.require(actual == expected, 'directory, metadata or contents mismatch')
        with args.hdf.open('rb') as f:
            f.seek(adfs.BOOT)
            owner = adfs.disc_record(b'Modes87', data_only=True)
            adfs.require(f.read(adfs.SECTOR) == adfs.boot_block(owner),
                         'wrong volume name, geometry or boot option')
            f.seek(0)
            digest = hashlib.sha256()
            for chunk in iter(lambda: f.read(1024 * 1024), b''):
                digest.update(chunk)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print('PASS: Modes87, 128 MiB FileCore, boot option 0, both maps and all four files')
    print(digest.hexdigest(), args.hdf)


if __name__ == '__main__':
    main()
