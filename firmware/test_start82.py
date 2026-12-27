#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the actual startup installer on a mock card in a private directory."""
from pathlib import Path
import tempfile
import subprocess as sp


def check(root):
    source = Path(__file__).parent/'Scripts/RiscPC_82.sh'
    fat = root/'fat'
    tmp = root/'tmp'
    cpu = fat/'games/RiscPC/Icebird/cpu82'
    script = fat/'Scripts'/source.name
    rbf = fat/'_Computer/RiscPC.rbf'
    hook = fat/'linux/user-startup.sh'
    backup = fat/'linux/user-startup.before-icebird82'
    support = root/'S99user'
    history = root/'calls'
    for folder in (tmp, cpu.parent, rbf.parent, script.parent, hook.parent):
        folder.mkdir(parents=True)
    rbf.touch()
    cpu.write_text('#!/bin/sh\necho "$1" >> "'+str(history)+'"\n')
    core = tmp/'CORENAME'
    core.write_text('MENU\n')
    script.write_text(source.read_text().replace('/tmp/',str(tmp)+'/').replace('/media/fat',str(fat))
                      .replace('/etc/init.d/S99user',str(support))
                      .replace('sleep 3',':').replace('sleep 5',':').replace('        sync\n','        :\n'))

    def call(answer='',*args,fail=False):
        result = sp.run(['sh',script,*args],input=answer+'\n',timeout=6,capture_output=True,text=True)
        assert bool(result.returncode)==fail, (answer,result)
        assert not list(tmp.glob('ice82.*')) and not list(hook.parent.glob('.ice82.*'))

    old_rbf=rbf.with_name('RiscPC_20261226.rbf')
    rbf.unlink()
    call('',fail=True)
    old_rbf.touch()
    call()
    assert history.read_text().splitlines()==['--menu-watch82'] and not hook.exists()
    history.unlink()
    old_rbf.rename(rbf)
    call('q')
    call('a',fail=True)
    call('','--bad',fail=True)
    assert not history.exists() and not hook.exists()
    call()
    assert history.read_text().splitlines()==['--menu-watch82'] and not hook.exists()
    core.write_text('RiscPC')
    call('a',fail=True)
    call('','--boot')
    core.write_text('MENU')
    support.touch()
    call('A')
    assert not backup.exists()
    assert hook.read_text().startswith('#!/bin/sh\n# BEGIN ICEBIRD')
    call('e')
    assert hook.read_text()=='#!/bin/sh\n'
    for content in [b'#!/bin/bash\n# x\nexit 0',b'echo hello\n',b'',b'#!/bin/sh\nexit 0\n']:
        hook.write_bytes(content)
        call('A')
        installed=hook.read_bytes()
        assert backup.read_bytes()==content
        assert installed.count(b'# BEGIN ICEBIRD')==1
        call('a')
        assert hook.read_bytes()==installed
        hook.write_bytes(installed.replace(b'--boot',b'--edited'))
        call('e',fail=True)
        assert b'--edited' in hook.read_bytes()
        hook.write_bytes(installed+b'\n# after\n')
        call('e')
        assert hook.read_bytes()==content+b'\n# after\n'
        assert backup.read_bytes()==content
        backup.unlink()
    assert history.read_text().splitlines()[-1]=='--menu-unwatch82'
    hook.unlink()
    hook.symlink_to(core)
    call('a',fail=True)
    assert core.read_text()=='MENU'
    assert not list(hook.parent.glob('.ice82.*'))
    print('PASS: session only, opt-in, boot, duplicate, backup, unrelated entries, refuse edited hook, remove')


if __name__=='__main__':
    with tempfile.TemporaryDirectory() as work:
        check(Path(work).resolve())
