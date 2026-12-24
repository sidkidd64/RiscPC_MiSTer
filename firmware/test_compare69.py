# SPDX-License-Identifier: GPL-2.0-only
"""Isolated A/B launch test with a mock guest and the actual menu supervisor."""
import fcntl
import os
from pathlib import Path
import subprocess as sp
import tempfile

from test_menu import STUB, wait_for


def exercise(src, root):
    media, temp = root/'media/fat', root/'tmp'
    folder = media/'games/RiscPC'
    control, legacy = folder/'Compare69', folder/'Compare68'
    scripts = media/'Scripts'
    for d in (temp, folder, scripts, media/'_Computer'):
        d.mkdir(parents=True)
    (media/'_Computer/RiscPC.rbf').write_bytes(b'core')
    (temp/'CORENAME').write_text('RiscPC')
    rom = folder/'RISCOS.ROM'
    rom.write_bytes(b'test-rom')
    disk = folder/'HD4-46.hdf'
    original = b'clean image\n'*1024
    disk.write_bytes(original)
    work = control/'Temporary'
    copy = work/'Work.hdf'
    log, prev = folder/'RiscPC.log', folder/'RiscPC.prev.log'
    log.write_text('prior run')
    prev.write_text('prior log tail')

    def rewrite(s):
        return (s.replace('/tmp/',str(temp)+'/').replace('/media/fat',str(media))
                .replace('/dev/mem',str(temp/'ddr')).replace('/proc/iomem',str(temp/'iomem'))
                .replace('/dev/MiSTer_cmd',str(temp/'command')).replace('sleep 6','true')
                .replace('sleep 3','true'))

    guest = STUB.replace('    puts("Watching");', r'''
    if (argc!=4 || strcmp(argv[1],"--hd4")) return 5;
    const char *profile=getenv("RISCPC_RESERVE");
    if (!profile) profile="unset";
    FILE *fd=fopen(argv[2],"ab");
    if (!fd || fprintf(fd,"guest %s",profile)<0 || fclose(fd)) return 6;
    printf("Watching reserve %s\n",profile);''')
    (root/'stub.c').write_text(rewrite(guest))
    for f in ('rpc_menu.h', 'rpc_osd.h', 'RiscPC.sh', 'Scripts/RiscPC_Stop.sh',
              'Scripts/RiscPC_Compare69.sh', 'Scripts/RiscPC_Classic69.sh'):
        dst = (root if f.endswith('.h') else media)/f
        dst.write_text(rewrite((src/f).read_text()))
    exe = media/'riscpc-desktop'
    sp.run(['gcc','-std=gnu11','-Wall','-Werror','-O2','stub.c','-o',str(exe)],
           cwd=root,check=True)
    binary = exe.read_bytes()

    def action(name, fail=False, args=()):
        # The requested profile must win over the parent shell.
        env = dict(os.environ,RISCPC_RESERVE='0' if name=='Compare69' else '1',
                   RISCPC_CPU='ARM610',RISCPC_RAM_MB='256')
        result = sp.run(['sh',str(scripts/('RiscPC_'+name+'.sh')),*args],
                        env=env,capture_output=True,timeout=5,text=True)
        assert bool(result.returncode)==fail, (name,result.stdout,result.stderr)
        return result.stdout

    def saved():
        return {p.read_text() for p in control.glob('Before.*/RiscPC*.log')}

    def watch(profile):
        def ready():
            try:
                s = log.read_text()
            except FileNotFoundError:
                return False
            return 'Watching reserve '+profile in s and 'HPS exit=' not in s
        wait_for(ready)

    try:
        # Valid media but no preinstalled comparison directory.
        for path in (disk, temp/'icebird-live.lock', temp/'riscpc68-compare.lock'):
            with path.open('ab') as active:
                fcntl.flock(active,fcntl.LOCK_EX)
                action('Compare69',True)
                action('Classic69',True)
        ctl = temp/'riscpc48-menu.fifo'
        os.mkfifo(ctl,0o600)
        fd = os.open(ctl,os.O_RDWR|os.O_NONBLOCK)
        try:
            fcntl.flock(fd,fcntl.LOCK_EX)
            action('Compare69',True)
        finally:
            os.close(fd)
        action('Classic69',True,('--classic',))
        action('Compare69',True,('--other',))
        assert not control.exists() and not legacy.exists()
        control.symlink_to(folder)
        action('Compare69',True)
        control.unlink()
        assert log.read_text()=='prior run' and prev.read_text()=='prior log tail'
        for name,profile in (('Compare69','1'),('Classic69','0')):
            assert 'CMOS-Reserve='+profile in action(name)
            watch(profile)
            assert 'Machine SA110/128' in log.read_text()
            assert '[--hd4]['+str(copy)+']['+str(rom)+']' in log.read_text()
            assert copy.read_bytes()==original+('guest '+profile).encode()
            assert disk.read_bytes()==original
            assert {'prior run','prior log tail'} <= saved()
            action('Compare69',True)
            action('Classic69',True)
            assert copy.read_bytes()==original+('guest '+profile).encode()
            if profile=='1':
                action('Stop')
            else:
                (temp/'guest-stop').touch()
            wait_for(lambda: 'HPS exit=0' in log.read_text() and not work.exists())
            assert 'Disk flushed' in log.read_text()
        assert 'Watching reserve 1' in prev.read_text() and prev.read_text() in saved()
        assert not legacy.exists() and not list(temp.glob('rpc-compare69.*'))

        # Neither an unrelated directory nor a symlink is a disposable image.
        before = log.read_bytes(),prev.read_bytes(),saved()
        work.mkdir()
        copy.write_bytes(b'foreign')
        action('Classic69',True)
        assert copy.read_bytes()==b'foreign'
        owner = work/'.session'
        owner.write_text('rpc-compare68.abcdef\n')
        action('Compare69',True)
        assert copy.read_bytes()==b'foreign'
        owner.write_text('rpc-compare69.abcdef\n')
        copy.unlink()
        copy.symlink_to(disk)
        action('Compare69',True)
        assert before==(log.read_bytes(),prev.read_bytes(),saved())
        copy.unlink()
        copy.write_bytes(b'leftover work after interrupted run')

        # Use the actual 68 entry point to verify mutual exclusion both ways.
        legacy.mkdir()
        for v in (64,68):
            f = 'Scripts/RiscPC_Compare%d.sh'%v
            (media/f).write_text(rewrite((src/f).read_text()))
        action('Compare68')
        watch('1')
        action('Compare69',True)
        action('Classic69',True)
        assert copy.read_bytes()==b'leftover work after interrupted run'
        action('Stop')
        wait_for(lambda: 'HPS exit=0' in log.read_text() and not (legacy/'Temporary').exists())
        action('Compare69')
        watch('1')
        action('Compare68',True)
        assert copy.read_bytes()==original+b'guest 1'
        action('Stop')
        wait_for(lambda: 'HPS exit=0' in log.read_text() and not work.exists())
        assert {'prior run','prior log tail'} <= saved()
        assert not list(temp.glob('rpc-compare69.*')) and disk.read_bytes()==original
        assert exe.read_bytes()==binary and rom.read_bytes()==b'test-rom'
    finally:
        (temp/'CORENAME').write_text('MENU')
    print('PASS: Compare69 and Classic69, shared 68 locks, isolated disks, backups and cleanup')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        exercise(Path(__file__).resolve().parent,Path(tmp))
