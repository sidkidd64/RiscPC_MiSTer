# SPDX-License-Identifier: GPL-2.0-only
"""Cold starts with a disposable copy. No device, guest ROM or disk needed."""
import fcntl
import os
from pathlib import Path
import subprocess as sp
import tempfile

from test_menu import STUB, wait_for


def exercise(src, root):
    media, temp = root/'media/fat', root/'tmp'
    folder = media/'games/RiscPC'
    control = folder/'Compare68'
    scripts = media/'Scripts'
    for d in (temp, control, scripts, media/'_Computer'):
        d.mkdir(parents=True)
    (media/'_Computer/RiscPC.rbf').write_bytes(b'core')
    (temp/'CORENAME').write_text('RiscPC')
    (folder/'RISCOS.ROM').write_bytes(b'test-rom')
    disk = folder/'HD4-46.hdf'
    original = b'clean image\n'*1024
    disk.write_bytes(original)
    work = control/'Temporary'
    copy = work/'Work.hdf'
    log = folder/'RiscPC.log'
    prev = folder/'RiscPC.prev.log'
    log.write_text('prior 68 run')
    prev.write_text('prior log tail')
    def rewrite(s):
        return (s.replace('/tmp/',str(temp)+'/').replace('/media/fat',str(media))
                .replace('/dev/mem',str(temp/'ddr')).replace('/proc/iomem',str(temp/'iomem'))
                .replace('/dev/MiSTer_cmd',str(temp/'command')).replace('sleep 6','true')
                .replace('sleep 3','true'))
    guest = STUB.replace('    puts("Watching");', r'''
    if (argc!=4 || strcmp(argv[1],"--hd4")) return 5;
    FILE *fd=fopen(argv[2],"ab");
    if (!fd || fprintf(fd,"guest %d",VERSION)<0 || fclose(fd)) return 6;
    printf("Watching guest %d\n",VERSION);''')
    (root/'stub.c').write_text(rewrite(guest))
    for f in ('rpc_menu.h', 'rpc_osd.h', 'RiscPC.sh', 'Scripts/RiscPC_Compare64.sh',
              'Scripts/RiscPC_Compare68.sh', 'Scripts/RiscPC_Stop.sh'):
        dst = (root if f.endswith('.h') else media)/f
        dst.write_text(rewrite((src/f).read_text()))
    images = (control/'desktop64',media/'riscpc-desktop')
    for exe, version in zip(images,(64,68)):
        sp.run(['gcc','-std=gnu11','-Wall','-Werror','-O2','-DVERSION='+str(version),
                'stub.c','-o',str(exe)],cwd=root,check=True)
    old = [p.read_bytes() for p in images]

    def action(name, fail=False):
        result = sp.run(['sh',str(scripts/('RiscPC_'+name+'.sh'))],capture_output=True,
                        timeout=5,text=True)
        assert bool(result.returncode)==fail, (name,result.stdout,result.stderr)
        return result.stdout
    def saved():
        return {p.read_text() for p in control.glob('Before.*/RiscPC*.log')}
    try:
        # Refuse concurrent access and unsafe destinations before touching media.
        for path in (disk, temp/'icebird-live.lock', temp/'riscpc68-compare.lock'):
            with path.open('ab') as active:
                fcntl.flock(active,fcntl.LOCK_EX)
                action('Compare64',True)
        ctl = temp/'riscpc48-menu.fifo'
        os.mkfifo(ctl,0o600)
        fd = os.open(ctl,os.O_RDWR|os.O_NONBLOCK)
        try:
            fcntl.flock(fd,fcntl.LOCK_EX)
            action('Compare68',True)
        finally:
            os.close(fd)
        work.mkdir()
        copy.write_bytes(b'foreign')
        action('Compare64',True)
        assert copy.read_bytes()==b'foreign'
        copy.unlink()
        (work/'.session').write_text('rpc-compare68.abcdef\n')
        copy.symlink_to(disk)
        action('Compare64',True)
        assert disk.read_bytes()==original and log.read_text()=='prior 68 run'
        copy.unlink()
        copy.write_bytes(b'leftover work after interrupted run')

        for version in (64,68):
            action('Compare'+str(version))
            wait_for(lambda: 'Watching guest '+str(version) in log.read_text())
            assert 'Machine SA110/128' in log.read_text()
            assert '[--hd4]['+str(copy)+']['+str(folder/'RISCOS.ROM')+']' in log.read_text()
            assert copy.read_bytes()==original+f'guest {version}'.encode()
            assert disk.read_bytes()==original
            assert {'prior 68 run','prior log tail'} <= saved()
            action('Compare68',True)
            action('Compare64',True)
            assert copy.read_bytes()==original+f'guest {version}'.encode()
            if version==64:
                action('Stop')
            else:
                (temp/'guest-stop').touch()
            wait_for(lambda: 'HPS exit=0' in log.read_text() and not work.exists())
            assert 'Disk flushed' in log.read_text()
        assert 'Watching guest 64' in prev.read_text() and prev.read_text() in saved()
        assert not list(temp.glob('rpc-compare68.*')) and disk.read_bytes()==original
        assert [p.read_bytes() for p in images]==old
    finally:
        (temp/'CORENAME').write_text('MENU')
    print('PASS: 64/68 cold starts, locks, private disk writes, log preservation and cleanup')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        exercise(Path(__file__).resolve().parent,Path(tmp))
