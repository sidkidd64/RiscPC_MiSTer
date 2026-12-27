#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compare the guest view with the isolated helper. Only artificial media."""
import fcntl
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile
import adfs
import bootdisc
import test_auto71 as prev


def run(cmd, helper, folder):
    boot=folder/'boot.hdf'
    data=folder/'data.hdf'
    copy=folder/'copy.hdf'
    profile=bootdisc.PROFILE+'VRAM'
    # Make the SVGA replacement observable, even when the stock display
    # already uses 800x600. A data volume contains no guest executables.
    migrated=b'|'+bootdisc.MONITOR[1:]+b'WimpMode 28'.ljust(len(bootdisc.MODES['VRAM'])-1)+b'\n'
    image=prev.fixture()
    image.add_file(profile,migrated,0xfeb)
    image.write(boot)
    adfs.Image('Data', data_only=True).write(data)
    before,other=prev.digest(boot),prev.digest(data)

    def invoke(mode,expected='-',secondary=data,mdf=False):
        trial=sp.run([*cmd,boot,secondary,expected],capture_output=True,timeout=120,
                     env={**os.environ,'RISCPC_CPU':'SA110','RISCPC_RAM_MB':'128',
                          'RISCPC_OVERLAY82':mode,'RISCPC_MDF87':str(int(mdf))})
        assert trial.returncode==0,(mode,trial.returncode,trial.stdout,trial.stderr)
        if expected!='-':
            print(trial.stdout.splitlines()[-1].decode())
    for mode in ('rma','vga'):
        with boot.open('rb') as f:
            fcntl.flock(f,fcntl.LOCK_EX|fcntl.LOCK_NB)
            invoke(mode)
            args=[*helper,copy]
            if mode=='rma': args.append('--svga')
            sp.run(args,check=True,stdin=f,timeout=120)
        invoke(mode,copy,secondary=data if mode=='rma' else '-')
        if mode=='rma':
            with copy.open('r+b') as out:
                pos=out.read().index(bootdisc.MONITOR)
                out.seek(pos)
                out.write(b'LoadModeFile ADFS::0.$.IceModes\n|'.ljust(len(bootdisc.MONITOR)-1))
            invoke(mode,copy,mdf=True)
            print('PASS: temporary IceModes PreDesk command and unmodified source')
        copy.unlink()
    invoke('1',boot)
    invoke('0')
    invoke('')
    invoke('RMA')
    invoke('rma',secondary=boot)
    invoke('rma',secondary=folder/'absent.hdf')
    assert prev.digest(boot)==before and prev.digest(data)==other
    boot.unlink()
    custom=prev.fixture()
    custom.add_file(profile,b'private'.ljust(len(migrated)),0xfeb)
    custom.write(boot)
    before=prev.digest(boot)
    invoke('rma')
    assert prev.digest(boot)==before
    print('PASS: overlay82 source hashes, read-only :5, invalid mode, lock, duplicate, missing and custom media')


if __name__=='__main__':
    args=sys.argv[1:]
    if len(args)<2:
        sys.exit('usage: test_overlay82.py [qemu-arm -cpu cortex-a9] test_overlay82 auto82')
    with tempfile.TemporaryDirectory() as work:
        run(args[:-1],args[:-2]+args[-1:],Path(work))
