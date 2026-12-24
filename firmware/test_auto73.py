#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Test the real helper with a disposable UniBoot fixture and both paths."""
from pathlib import Path
import tempfile
import subprocess as sp
import sys
import fcntl
import adfs
import bootdisc
import test_auto71 as prev


def run(cmd,root,archive):
    original=bootdisc.MONITOR+bootdisc.MODES['VRAM']
    migrated=b'|'+bootdisc.MONITOR[1:]+b'WimpMode 28'.ljust(len(bootdisc.MODES['VRAM'])-1)+b'\n'
    base=bootdisc.PROFILE+'VRAM'
    src,dst=root/'source.hdf',root/'temporary.hdf'
    def invoke(accept,*flags):
        before=prev.digest(src)
        with src.open('rb') as f:
            fcntl.flock(f,fcntl.LOCK_EX|fcntl.LOCK_NB)
            r=sp.run(cmd+[str(dst),*flags],stdin=f,capture_output=True,timeout=120)
        assert r.returncode==int(not accept),(flags,r.returncode,r.stdout,r.stderr)
        assert prev.digest(src)==before and dst.exists()==accept
    for test in (['real'] if archive else ['migrated','overridden','custom','missing','stock']):
        im=prev.fixture(uniboot=archive)
        name=base
        if not archive:
            if test!='missing':
                im.add_file(base,original if test=='stock' else migrated,0xfeb)
            im.add_file('Data/VRAM',migrated,0xfeb)
            if test in ['overridden','custom']:
                name=name.replace('RO370Hook','Choices')
                im.add_file(name,migrated if test=='overridden' else b'|private\n',0xfeb)
        files=im.write(src)
        if test in ('missing','custom'):
            invoke(False,'--svga')
        else:
            assert files[name][3] in [migrated,original]
            invoke(False,'--unknown')
            invoke(True,'--svga')
            a,b,c,data=files[prev.HOOK]
            files[prev.HOOK]=a,b,c,data.replace(prev.MARKER,prev.REPLACEMENT)
            files[name]=(*files[name][:3],original)
            assert adfs.verify(dst)==files
            dst.unlink()
        src.unlink()
    print('PASS: isolated SVGA + AddToRMA in UniBoot, compared all files, source unchanged', 'real' if archive else 'synthetic')


if __name__=='__main__':
    args=sys.argv[1:]
    archive=None
    if args[:1]==['--uniboot']: archive,args=Path(args[1]),args[2:]
    with tempfile.TemporaryDirectory() as work: run(args,Path(work),archive)
