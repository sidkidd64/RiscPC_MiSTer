# SPDX-License-Identifier: GPL-2.0-only
"""Run the 76 launcher with the actual supervisor. Test the copier separately."""
import os
from pathlib import Path
import subprocess as sp
import tempfile
from test_menu import STUB, wait_for


def exercise(src, root):
    media, temp = root/'media/fat', root/'tmp'
    folder = media/'games/RiscPC'
    control = folder/'Compare76'
    scripts = media/'Scripts'
    for d in (temp, control, scripts, media/'_Computer'):
        d.mkdir(parents=True)
    (control/'RiscPC.rbf').write_bytes(b'core')
    fifo=temp/'command'
    os.mkfifo(fifo)
    fd=os.open(fifo,os.O_RDWR|os.O_NONBLOCK)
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
    helper = control/'auto76'

    def rewrite(s):
        return (s.replace('/tmp/',str(temp)+'/').replace('/media/fat',str(media))
                .replace('/dev/mem',str(temp/'ddr')).replace('/proc/iomem',str(temp/'iomem'))
                .replace('/dev/MiSTer_cmd',str(temp/'command')).replace('sleep 6','true')
                .replace('sleep 3','true'))

    def run(name, fail=False, args=()):
        env = dict(os.environ,RISCPC_RESERVE='0',RISCPC_STREAM_STM='0', RISCPC_STREAM_LOAD='0',
                   RISCPC_LEGACY_FLYBACK='1', RISCPC_RGB332='1', RISCPC_BASE74='1', RISCPC_TEST75='1', RISCPC_TEST74='1', RISCPC_CADENCE='1', RISCPC_STREAM='0',
                   RISCPC_CPU='ARM610',RISCPC_RAM_MB='256')
        result = sp.run(['sh',str(scripts/('RiscPC_'+name+'.sh')),*args],
                        env=env,capture_output=True,timeout=8,text=True)
        assert bool(result.returncode)==fail,(name,result.stdout,result.stderr)

    guest = STUB.replace('    puts("Watching");', r'''
    if (argc!=4 || strcmp(argv[1],"--hd4")) return 5;
    if (strcmp(getenv("RISCPC_RMA_TRACE"),"1") ||
        strcmp(getenv("RISCPC_REWATCH"),"1") ||
        strcmp(getenv("RISCPC_RESERVE"),"1")) return 6;
    if (strcmp(getenv("RISCPC_STREAM_STM"),"1") || getenv("RISCPC_STREAM")) return 7;
    if (strcmp(getenv("RISCPC_SVGA73"),"1")) return 8;
    if (strcmp(getenv("RISCPC_TEST76"),"1")) return 9;
    if (getenv("RISCPC_TEST75") || getenv("RISCPC_BASE74") || getenv("RISCPC_TEST74") || getenv("RISCPC_LEGACY_FLYBACK")) return 11;
    const char *old=getenv("RISCPC_RGB332");
    if (strcmp(getenv("RISCPC_TRACE_NAME"),"Palette76") ? !!old : (!old || strcmp(old,"1"))) return 10;
    if (old) for (int i=0;i<600;++i) printf("%01023d\n",i);
    const char *c=getenv("RISCPC_MONITOR");
    printf("Watching %s %s %s\n",getenv("RISCPC_TRACE_NAME"),getenv("RISCPC_STREAM_LOAD"),c ? c : "auto");''')
    (root/'stub.c').write_text(rewrite(guest))
    for f in ('rpc_menu.h', 'rpc_osd.h', 'RiscPC.sh', 'Scripts/RiscPC_Stop.sh',
              'Scripts/RiscPC_RMA76.sh','Scripts/RiscPC_VGA76.sh','Scripts/RiscPC_Palette76.sh'):
        dst = (root if f.endswith('.h') else media)/f
        dst.write_text(rewrite((src/f).read_text()))
    exe = media/'riscpc-desktop'
    sp.run(['gcc','-std=gnu11','-Wall','-Werror','-O2','stub.c','-o',str(exe)],
           cwd=root,check=True)
    (control/'cpu76').write_bytes(exe.read_bytes())
    try:
        run('RMA76',True)
        (temp/'CORENAME').write_text('MENU')
        run('VGA76',True)
        run('VGA76',True,('--manual',))
        helper.symlink_to(disk)
        run('RMA76',True)
        helper.unlink()
        helper.write_text('#!/bin/sh\nexit 1\n')
        run('RMA76',True)
        assert not work.exists() and disk.read_bytes()==original and log.read_text()=='prior run'
        helper.write_text('#!/bin/sh\nset -eC\ncat > "$1"\necho "boot$2" >> "$1"\n')
        for name in ('RMA76','VGA76','Palette76'):
            (temp/'CORENAME').write_text('Menu\n')
            run(name)
            def request():
                try: data=os.read(fd,256)
                except BlockingIOError: return False
                assert data==f'load_core {control}/RiscPC.rbf\n'.encode(),data
                return True
            wait_for(request)
            run('RMA76',True)
            (temp/'CORENAME').write_text('RiscPC')
            marker='Watching '+name+(' 1 1' if name!='VGA76' else ' 1 auto')
            wait_for(lambda: log.exists() and marker in log.read_text())
            assert 'Machine SA110/128' in log.read_text()
            assert '[--hd4]['+str(copy)+']['+str(rom)+']' in log.read_text()
            assert copy.read_bytes()==original+(b'boot--svga\n' if name!='VGA76' else b'boot\n')
            run('RMA76',True)
            run('Stop')
            wait_for(lambda: 'HPS exit=0' in log.read_text() and not work.exists())
            assert (control/(name+'.log')).read_bytes()==log.read_bytes()
            if name=="Palette76": assert log.stat().st_size>512*1024
            assert disk.read_bytes()==original
        assert {'prior run','prior log tail'} <= {p.read_text() for p in control.glob('Before.*/RiscPC*.log')}
        assert not list(temp.glob('rpc-compare76.*'))
    finally:
        os.close(fd)
        (temp/'CORENAME').write_text('MENU')
    print('PASS: RMA76, VGA76, private RBF, isolated boot, policy overrides, locks and logs')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        exercise(Path(__file__).resolve().parent,Path(tmp))
