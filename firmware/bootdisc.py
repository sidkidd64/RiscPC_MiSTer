#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Personal RISC OS 3.70 ADFS installation. Never writes to an existing HDF."""
from hashlib import sha256
from pathlib import Path
import os
import sys
import tempfile
from archives import PACKAGES, SYSTEM, SYSTEM_URL, CALLASWI_SHA256, acquire
from adfs import Image, encoded


# The stock 3.70 PreDesk scripts select 800x600 or 1024x768. The
# numbered VGA mode needs no monitor file. Preserve command positions,
# file length and ARC0 metadata for the guest's configuration utility.
PROFILE = '!Boot/RO370Hook/Boot/PreDesk/Configure/'
MONITOR = b'LoadModeFile BootResources:Configure.Monitors.Acorn.AKF60\n'
MODES = {'VRAM': b'WimpMode X800 Y600 C256\n', 'NoVRAM': b'WimpMode X1024 Y768 C256\n'}

# Use a private module in the application, not a global !System upgrade.
# Preserve the upstream loader and all its module checks byte for byte.
EDITOR_LOADER = (
    b'RMEnsure UtilityModule 5.00 RMEnsure CallASWI 0.03 RMLoad <Obey$Dir>.CallASWI\n'
    b'RMEnsure UtilityModule 5.00 RMEnsure CallASWI 0.03 Error StrongED needs CallASWI 0.03 or later\n')


def prepare_editor(image, dest, folder):
    _, module = acquire(SYSTEM, folder)
    base = dest + '/!StrongED/'
    image.add_file(base + 'CallASWI', module, 0xffa)
    run = image.root.children[encoded(dest).upper()].children[b'!STRONGED'].children[b'!RUN']
    if not run.data or run.meta[0] >> 8 != 0xffffeb:
        raise ValueError('Expected an Obey file for !StrongED.!Run')
    original = run.data
    run.data = EDITOR_LOADER + original
    run.length = len(run.data)
    image.payload += len(EDITOR_LOADER)
    return original


def check_editor(entries, dest, original):
    base = dest.lower() + '/!stronged/'
    load, _, flags, data = entries[base + 'callaswi']
    if load >> 8 != 0xfffffa or not flags & 1 or sha256(data).hexdigest() != CALLASWI_SHA256:
        raise ValueError('Bad CallASWI readback')
    load, _, flags, data = entries[base + '!run']
    if load >> 8 != 0xffffeb or not flags & 1 or data != EDITOR_LOADER + original:
        raise ValueError('Bad StrongED loader readback')
    if not entries[base + '!runimage'][3] or dest.lower() + '/!stred_cfg' not in entries:
        raise ValueError('Incomplete editor or configuration')
    for tool in ('heapsort32', 'basicrun', 'dialogue', 'strongkeys', 'strongtask'):
        if not entries[base + 'tools/' + tool][3]:
            raise ValueError('Missing StrongED tool ' + tool)
    print('PASS: StrongED loader (FEB), original !Run checks, !StrED_cfg and CallASWI 0.20 (FFA)')


def mode28(image):
    expected = {}
    for leaf, command in MODES.items():
        name = PROFILE + leaf
        node = image.root
        for part in name.split('/'):
            node = node.children.get(encoded(part).upper())
            if node is None:
                break
        if not node or node.data not in (MONITOR + command, b'|' + MONITOR[1:] + command):
            print('Custom or absent profile, leaving unchanged:', name)
            continue
        node.data = b'|' + MONITOR[1:] + b'WimpMode 28'.ljust(len(command)-1) + b'\n'
        if len(node.data) != node.length or node.meta[0] >> 8 != 0xffffeb:
            raise ValueError('Unexpected screen profile format: ' + name)
        expected[name] = node.data
    return expected


def install(target, folder, test=False, editor_only=False):
    if target.exists():
        raise FileExistsError(f'{target} existiert bereits. Keine Datei wurde ersetzt.')
    editor_dir = 'Editor47' if editor_only else 'Apps'
    image = Image(editor_dir, data_only=True) if editor_only else Image()
    expected = []
    skipped = set()
    for filename, (app, _) in PACKAGES.items():
        stable = filename == 'StrongED469.zip'
        if (editor_only and app != '!StrongED') or (stable and not editor_only):
            continue
        path, root = acquire(filename, folder)
        dest = 'Stable' if stable else {'!StrongED': editor_dir, '!SparkFS': 'Tools', '!Boot': ''}[app]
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
                try:
                    for part in parts:
                        encoded(part)
                except (UnicodeError, ValueError):
                    if len(skipped) < 120:
                        print('Omitted incompatible editor entry', ascii(n))
                    skipped.add(n)
                    return
            selected.add('/'.join(parts).lower())
            return '/'.join(parts) + ('/' if info.is_dir() else '')

        image.add_zip(path, dest=dest, select=select)
        if app == '!StrongED' and '!stronged/!runimage' not in selected:
            raise ValueError('!StrongED.!RunImage fehlt')
        print('Import', dest or '$', app, len(selected))
    original = prepare_editor(image, editor_dir, folder)
    profiles = {} if editor_only else mode28(image)
    if test and not editor_only and len(profiles) != 2:
        raise ValueError('Expected both UniBoot 3.70 screen profiles')
    if skipped:
        print('StrongED: optionale Modi und Zeichensaetze ausgelassen', len(skipped))
    if editor_only:
        text = (
            'Kopiere den ganzen Ordner Editor47 von :5 in das Hauptverzeichnis\n'
            'von :4. Vorhandene Ordner nicht ueberschreiben.\n'
            'Starte !StrongED aus der Kopie auf :4. !StrED_cfg daneben lassen.\n'
            'Bei Problemen nach einem Neustart stattdessen den Ordner Stable\n'
            'mit StrongED 4.69f14 kopieren und diese Version getrennt testen.\n'
            'Nach dem Herunterfahren kannst du wieder deine Demos an :5 einbinden.\n')
    else:
        text = (
            'Apps.!StrongED    Texteditor\nTools.!SparkFS    Archive\n'
            'Documents         Hier kannst du dein Bild aus !Paint speichern.\n'
            'Die zweite IDE-Platte :5 ist schreibgeschuetzt.\n'
            'Vor dem Beenden immer zuerst RISC OS herunterfahren.\n')
    image.add_file('LiesMich', ('RiscPC v0.0.47  /  Icebird Edition\n\n' + text).encode('ascii'))
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        tmpfile = Path(tmp)/'new.hdf'
        entries = image.write(tmpfile)
        folded = {k.lower(): v for k,v in entries.items()}
        check_editor(folded, editor_dir, original)
        if editor_only:
            if set(image.root.children) != {b'EDITOR47', b'STABLE', b'LIESMICH'}:
                raise ValueError('Unexpected files on transfer disc')
            load, _, flags, data = folded['stable/!stronged/!run']
            if (load >> 8 != 0xffffeb or not flags & 1 or
                    b'RMEnsure UtilityModule 3.70 RMEnsure CallASWI 0.02' not in data or
                    not folded['stable/!stronged/!runimage'][3]):
                raise ValueError('Invalid StrongED 4.69f14 fallback')
            print('PASS: StrongED 4.69f14 in Stable with original loader')
        for name, body in profiles.items():
            load, _, _, data = folded[name.lower()]
            if load >> 8 != 0xffffeb or data != body:
                raise ValueError('Bad Mode 28 readback: ' + name)
            print('PASS: WimpMode 28 readback', name, len(data), 'bytes')
        for name in expected:
            load, _, flags, data = folded[name.lower()]
            if not data or not flags & 1 or load >> 20 != 0xfff:
                raise ValueError('Ungueltige !Run-Datei: ' + name)
            print('Checked', name, 'type %03x' % ((load >> 8) & 4095), len(data), 'bytes')
        if os.name == 'nt':
            tmpfile.rename(target)  # On Windows rename fails if the target exists
        else:
            os.link(tmpfile, target)
    print('PASS: ADFS 128 MiB /', len(entries), 'objects /',
          'Editor47 + Stable' if editor_only else '!Boot + !StrongED + !SparkFS')
    print('Fertig. Diese Datei nach /media/fat/games/RiscPC/ kopieren:')
    print(target.resolve())
    if editor_only:
        print('Vorhandene Dateien nicht ersetzen. Bei gestopptem Desktop starten mit')
        print('sh /media/fat/RiscPC.sh Editor.hdf')
        print(text)


def main():
    args = sys.argv[1:]
    if args not in ([], ['--editor'], ['--test'], ['--test-editor']):
        raise SystemExit('Usage: bootdisc.py [--editor | --test | --test-editor]')
    editor_only = args in (['--editor'], ['--test-editor'])
    filename = 'Editor.hdf' if editor_only else 'HD4.hdf'
    if args in (['--test'], ['--test-editor']):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp)/filename
            install(path, Path(temp), test=True, editor_only=editor_only)
            try:
                install(path, Path(temp), editor_only=editor_only)
            except FileExistsError:
                print('PASS: existing images protected')
            else:
                raise AssertionError('Overwrite protection failed')
        return
    print('RiscPC v0.0.47 - Persoenliche ADFS-Platte fuer RISC OS 3.70\n')
    print('Laedt StrongED und !System (nur CallASWI) direkt von den Anbietern.')
    if editor_only:
        print('Enthaelt StrongED 4.70a22 und zusaetzlich die stabile Version 4.69f14.')
    else:
        print('Zusaetzlich werden UniBoot und SparkFS geladen.')
    print('Es gelten deren Bedingungen. Nur fuer deinen eigenen RiscPC verwenden.')
    print('https://stronged.iconbar.com/')
    print(SYSTEM_URL)
    if not editor_only:
        print('https://www.riscos.com/ftp_space/370/index.htm')
        print('https://www.davidpilling.com/wiki/index.php/SparkFS')
    print('Dein ROM und deine Festplatten bleiben lokal. Keine Uploads.')
    if input(f'Download und neues {filename} erstellen? [j/N] ').strip().lower() not in ('j', 'ja', 'y', 'yes'):
        return
    try:
        folder = Path('Setup')
        folder.mkdir(exist_ok=True)
        install(Path(filename), folder, editor_only=editor_only)
    except Exception as exc:
        print('\nAbbruch:', exc)
        raise SystemExit(1)


if __name__ == '__main__':
    main()
