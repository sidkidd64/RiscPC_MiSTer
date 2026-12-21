#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Offline tests using synthetic archives. --test-editor checks the real downloads."""
from contextlib import redirect_stdout
from hashlib import sha256
from io import StringIO
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile, ZipInfo

import adfs
import archives
import bootdisc


MODULE = b'Test module'.ljust(5228, b'\x00')
PRIMARY = b'Run <StrongED$Dir>.Tools.GetClibInfo\nIf StrongED$OSVsn < 500 Then Run <StrongED$Dir>.Tools.HeapSort32\n'
STABLE = b'RMEnsure UtilityModule 3.70 RMEnsure CallASWI 0.02 RMLoad System:Modules.CallASWI\n'


def member(archive, name, data, kind=0xfff):
    info = ZipInfo(name)
    info.extra = struct.pack('<HH4sIIII', 0x4341, 20, b'ARC0', *adfs.file_info(kind), 0)
    archive.writestr(info, data)


class EditorTest(unittest.TestCase):
    def setUp(self):
        # Never log a synthetic module's hash as an upstream verification.
        capture = redirect_stdout(StringIO())
        capture.__enter__()
        self.addCleanup(capture.__exit__, None, None, None)
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.folder = Path(tmp.name)
        self.setup = self.folder / 'Setup'
        self.setup.mkdir()
        self.target = self.folder / 'Editor.hdf'
        self.primary = self.setup / 'StrongED.zip'
        self.stable = self.setup / 'StrongED469.zip'
        for path, prefix, run in [(self.primary, 'StrongED/', PRIMARY), (self.stable, '', STABLE)]:
            with ZipFile(path, 'w') as archive:
                member(archive, prefix + '!StrED_cfg/Choices', b'Config')
                base = prefix + '!StrongED/'
                member(archive, base + '!Run', run, 0xfeb)
                member(archive, base + '!RunImage', b'Editor', 0xff8)
                member(archive, base + '!Boot', b'Boot', 0xfeb)
                for leaf in ('AppVars', 'ConfigDir', 'SetupCfg', 'OSversion', 'ThemeInit',
                             'ClaimFiles', 'OldTmps', 'NewTmps'):
                    member(archive, base + 'StartUp/' + leaf, b'Test', 0xfeb)
                member(archive, base + 'Defaults/StartUp/UserInit', b'Test', 0xfeb)
                member(archive, prefix + '!StrED_cfg/UserPrefs/StartUp/UserInit', b'Test', 0xfeb)
                for tool in ('Dialogue', 'BasicRun', 'StrongKeys', 'StrongTask', 'KeyExtend'):
                    member(archive, base + 'Tools/' + tool, b'Test', 0xffa)
                for tool in ('ResFind','Export','ChkSprites'):
                    member(archive, base + 'Tools/' + tool, b'Test', 0xffb)
                if prefix:
                    for tool in ('GetClibInfo','HeapSort32'):
                        member(archive, base + 'Tools/' + tool, b'Test', 0xffc)
        self.system()
        digest = sha256(MODULE).hexdigest()
        pins = {p.name: sha256(p.read_bytes()).hexdigest() for p in (self.primary, self.stable)}
        for p in (patch.dict(archives.EXPECTED, pins),
                  patch.object(archives, 'CALLASWI_SHA256', digest),
                  patch.object(bootdisc, 'CALLASWI_SHA256', digest),
                  patch.object(archives, 'build_opener', side_effect=AssertionError('Network access'))):
            p.start()
            self.addCleanup(p.stop)

    def system(self, data=MODULE, kind=0xffa):
        with ZipFile(self.setup / archives.SYSTEM, 'w') as archive:
            member(archive, archives.CALLASWI, data, kind)
            member(archive, '!System/310/Modules/Other', b'Do not copy', 0xffa)

    def check_primary(self, entries, dest):
        self.assertEqual(entries[dest + '/!StrED_cfg/Choices'][3], b'Config')
        base = dest + '/!StrongED/'
        run = entries[base + '!Run']
        self.assertEqual(run[0] >> 8, 0xffffeb)
        self.assertIn(b'RMEnsure CallASWI 0.03 RMLoad <Obey$Dir>.CallASWI\n', run[3])
        self.assertEqual(run[3], bootdisc.EDITOR_LOADER + PRIMARY.replace(b'GetClibInfo', b'GetClibInf'))
        self.assertIn(base + 'Tools/GetClibInf', entries)
        self.assertEqual(entries[base + 'StartUp/AppVars'][3], b'Test')
        module = entries[base + 'CallASWI']
        self.assertEqual((module[0] >> 8, module[3]), (0xfffffa, MODULE))
        self.assertFalse(any('!System' in n or 'Other' in n for n in entries))

    def test_transfer(self):
        keep = [self.folder / p for p in ('HD4.hdf', 'HD4-46.hdf', 'Demos.hdf')]
        for path in keep:
            path.write_bytes(b'Existing disc')
        bootdisc.install(self.target, self.setup, test=True, editor_only=True)
        with self.assertRaises(FileExistsError):
            bootdisc.install(self.target, self.setup, editor_only=True)
        for path in keep:
            self.assertEqual(path.read_bytes(), b'Existing disc')
        entries = adfs.verify(self.target)
        self.assertEqual({p for p in entries if '/' not in p}, {'Editor47', 'Stable', 'LiesMich'})
        self.check_primary(entries, 'Editor47')
        self.assertEqual(entries['Stable/!StrongED/!Run'][3], bootdisc.EDITOR_LOADER + STABLE)
        self.assertEqual(entries['Stable/!StrongED/CallASWI'][3], MODULE)
        with self.target.open('rb') as f:
            f.seek(0xdc0)
            self.assertEqual(f.read(60), adfs.disc_record(b'Editor47', data_only=True))

    def test_fresh(self):
        self.stable.unlink()
        with ZipFile(self.setup / 'UniBoot.zip', 'w') as archive:
            member(archive, '!Boot/!Run', b'Desktop\n', 0xfeb)
            for name, mode in bootdisc.MODES.items():
                member(archive, bootdisc.PROFILE + name, bootdisc.MONITOR + mode, 0xfeb)
        with ZipFile(self.setup / 'SparkFS.zip', 'w') as archive:
            member(archive, '!SparkFS/!Run', b'Test', 0xfeb)
        target = self.folder / 'HD4.hdf'
        bootdisc.install(target, self.setup, test=True)
        entries = adfs.verify(target)
        self.check_primary(entries, 'Apps')
        self.assertNotIn('Stable', entries)
        self.assertIn(b'WimpMode 28', entries[bootdisc.PROFILE + 'VRAM'][3])

    def test_incomplete_copy(self):
        bootdisc.install(self.target, self.setup, test=True, editor_only=True)
        files = {k.lower(): v for k,v in adfs.verify(self.target).items()}
        for name in ('startup/appvars', 'tools/getclibinf', 'callaswi', 'startup/setupcfg'):
            bad = files.copy()
            del bad['editor47/!stronged/' + name]
            with self.subTest(name=name), self.assertRaises((KeyError, ValueError)):
                bootdisc.check_editor(bad, 'Editor47', PRIMARY.replace(b'GetClibInfo', b'GetClibInf'))

    def test_zap_layout(self):
        for prefix, root in (('!Boot/Choices/', '!ZapUser'), ('!Boot/Resources/', '!ZapFonts')):
            for leaf in ('!Boot','!Run'):
                self.assertEqual(bootdisc.zap_path(ZipInfo(prefix+root+'/'+leaf)), '!Zap/'+root+'/'+leaf)
        self.assertIsNone(bootdisc.zap_path(ZipInfo('!Boot/Choices/Other')))
        self.assertEqual(bootdisc.zap_path(ZipInfo('!Zap/Code/Tools/1KillDAreas')), '!Zap/Code/Tools/KillDAreas')

    def test_invalid_module(self):
        for data, kind in [(MODULE, 0xfff), (b'X' * len(MODULE), 0xffa), (b'', 0xffa)]:
            self.system(data, kind)
            with self.assertRaises(ValueError):
                bootdisc.install(self.target, self.setup, editor_only=True)
            self.assertFalse(self.target.exists())

    def test_invalid_editor(self):
        for path in (self.primary, self.stable):
            with ZipFile(path, 'a') as archive:
                member(archive, 'Extra', b'Unpinned archive')
            with self.assertRaises(ValueError):
                archives.acquire(path.name, self.setup)


if __name__ == '__main__':
    unittest.main()
