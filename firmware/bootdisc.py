#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Personal RISC OS 3.70 ADFS installation. Never writes to an existing HDF."""
from pathlib import Path
import os
import sys
import tempfile
from archives import PACKAGES, acquire
from adfs import Image, encoded


def install(target, folder):
    if target.exists():
        raise FileExistsError(f'{target} existiert bereits. Keine Datei wurde ersetzt.')
    image = Image()
    expected = []
    skipped = set()
    for filename, (app, _) in PACKAGES.items():
        path, root = acquire(filename, folder)
        dest = {'!StrongED': 'Apps', '!SparkFS': 'Tools', '!Boot': ''}[app]
        expected.append('/'.join(p for p in (dest,app,'!Run') if p))
        parent = root[:-len(app)]
        selected = set()

        def select(info):
            n = info.filename.replace('\\','/')
            if not n.startswith(parent):
                return
            n = n[len(parent):].strip('/')
            if not n:
                return
            parts = n.split('/')
            if parts[0].lower() == app.lower():
                parts[0] = app
            elif app != '!StrongED' or parts[0].lower() not in ('!stred_cfg', '!readme1st', 'install'):
                return
            if app == '!StrongED':
                # Long names and directories of >77 entries cannot be
                # represented by RISC OS 3.70. Keep the editor, config and
                # a selection of complete modes suitable for this guest.
                if (len(parts) > 3 and parts[1].lower() == 'defaults' and
                        parts[2].lower() == 'modes' and parts[3].lower() not in
                        ('base', 'basic', 'basasm', 'bbc', 'bbc basic', 'assembler', 'asm',
                         'arm', 'armasm', 'c', 'c++', 'css', 'html', 'obey', 'text', 'plain',
                         'python', 'makefile', 'modefile', 'stronged', 'wimp', 'script',
                         'filetype', 'modes', 'tokenise', 'lua', 'taskwindow', 'zap')):
                    skipped.add(parts[3])
                    return
                if len(parts) > 2 and parts[1].lower() == 'defaults' and parts[2].lower() in ('modes','bitmaps'):
                    try:
                        for part in parts[3:]:
                            encoded(part)
                    except (UnicodeError, ValueError):
                        skipped.add('/'.join(parts[2:4]))
                        return
            selected.add('/'.join(parts).lower())
            return '/'.join(parts) + ('/' if info.is_dir() else '')

        image.add_zip(path, dest=dest, select=select)
        if app == '!StrongED' and '!stronged/!runimage' not in selected:
            raise ValueError('!StrongED.!RunImage fehlt')
        print('Import', dest or '$', app, len(selected))
    if skipped:
        print('StrongED: optionale Modi und Zeichensaetze ausgelassen', len(skipped))
    image.add_file('LiesMich', (
        'RiscPC v0.0.45  /  Icebird Edition\n\n'
        'Apps.!StrongED    Texteditor\nTools.!SparkFS    Archive\n'
        'Documents         Hier kannst du dein Bild aus !Paint speichern.\n'
        'Die zweite IDE-Platte :5 ist schreibgeschuetzt.\n'
        'Vor dem Beenden immer zuerst RISC OS herunterfahren.\n').encode('ascii'))
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        tmpfile = Path(tmp)/'new.hdf'
        entries = image.write(tmpfile)
        folded = {k.lower(): v for k,v in entries.items()}
        for name in expected:
            load, _, flags, data = folded[name.lower()]
            if not data or not flags & 1 or load >> 20 != 0xfff:
                raise ValueError('Ungueltige !Run-Datei: ' + name)
            print('Checked', name, 'type %03x' % ((load >> 8) & 4095), len(data), 'bytes')
        if os.name == 'nt':
            tmpfile.rename(target)  # On Windows rename fails if the target exists
        else:
            os.link(tmpfile, target)
    print('PASS: ADFS 128 MiB /', len(entries), 'objects / !Boot + !StrongED + !SparkFS')
    print('Fertig. Diese Datei nach /media/fat/games/RiscPC/ kopieren:')
    print(target.resolve())


def main():
    if len(sys.argv) > 1 and sys.argv[1:] != ['--test']:
        raise SystemExit('Usage: bootdisc.py')
    if sys.argv[1:] == ['--test']:
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp)/'HD4.hdf'
            install(path, Path(temp))
            try:
                install(path, Path(temp))
            except FileExistsError:
                print('PASS: existing images protected')
            else:
                raise AssertionError('Overwrite protection failed')
        return
    print('RiscPC v0.0.45 - Persoenliche ADFS-Bootplatte fuer RISC OS 3.70\n')
    print('Laedt UniBoot, StrongED und SparkFS direkt von den Anbietern.')
    print('Es gelten deren Bedingungen. Nur fuer deinen eigenen RiscPC verwenden.')
    print('https://www.riscos.com/ftp_space/370/index.htm')
    print('https://stronged.iconbar.com/')
    print('https://www.davidpilling.com/wiki/index.php/SparkFS')
    print('Dein ROM und deine Festplatten bleiben lokal. Keine Uploads.')
    if input('Download und neues HD4.hdf erstellen? [j/N] ').strip().lower() not in ('j', 'ja', 'y', 'yes'):
        return
    try:
        folder = Path('Setup')
        folder.mkdir(exist_ok=True)
        install(Path('HD4.hdf'), folder)
    except Exception as exc:
        print('\nAbbruch:', exc)
        raise SystemExit(1)


if __name__ == '__main__':
    main()
