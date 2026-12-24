# SPDX-License-Identifier: GPL-2.0-only
"""Run the 71 launcher with the actual supervisor. Test the copier separately."""
import os
from pathlib import Path
import subprocess as sp
import tempfile
from test_menu import STUB, wait_for


def exercise(src, root):
    media, temp = root/'media/fat', root/'tmp'
    folder = media/'games/RiscPC'
    control = folder/'Compare71'
    scripts = media/'Scripts'
    for d in (temp, control, scripts, media/'_Computer'):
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
    tool = control/'RMA71.hdf'
    helper = control/'auto71'

    def rewrite(s):
        return (s.replace('/tmp/',str(temp)+'/').replace('/media/fat',str(media))
                .replace('/dev/mem',str(temp/'ddr')).replace('/proc/iomem',str(temp/'iomem'))
                .replace('/dev/MiSTer_cmd',str(temp/'command')).replace('sleep 6','true')
                .replace('sleep 3','true'))

    def run(name, fail=False, args=()):
        env = dict(os.environ,RISCPC_RESERVE='0',RISCPC_STREAM_STM='0',
                   RISCPC_CPU='ARM610',RISCPC_RAM_MB='256')
        result = sp.run(['sh',str(scripts/('RiscPC_'+name+'.sh')),*args],
                        env=env,capture_output=True,timeout=8,text=True)
        assert bool(result.returncode)==fail,(name,result.stdout,result.stderr)

    guest = STUB.replace('    puts("Watching");', r'''
    if ((argc!=4 && argc!=6) || strcmp(argv[1],"--hd4")) return 5;
    if (strcmp(getenv("RISCPC_RMA_TRACE"),"1") ||
        strcmp(getenv("RISCPC_REWATCH"),"1") ||
        strcmp(getenv("RISCPC_RESERVE"),"1")) return 6;
    printf("Watching %s %s\n",getenv("RISCPC_TRACE_NAME"),getenv("RISCPC_STREAM_STM"));''')
    (root/'stub.c').write_text(rewrite(guest))
    for f in ('rpc_menu.h', 'rpc_osd.h', 'RiscPC.sh', 'Scripts/RiscPC_Stop.sh',
              'Scripts/RiscPC_RMA71.sh','Scripts/RiscPC_Control71.sh',
              'Scripts/RiscPC_Manual71.sh','Scripts/RiscPC_Compare71.sh'):
        dst = (root if f.endswith('.h') else media)/f
        dst.write_text(rewrite((src/f).read_text()))
    exe = media/'riscpc-desktop'
    sp.run(['gcc','-std=gnu11','-Wall','-Werror','-O2','stub.c','-o',str(exe)],
           cwd=root,check=True)
    (control/'cpu71').write_bytes(exe.read_bytes())
    try:
        run('RMA71',True)
        run('Manual71',True)
        run('Control71',True,('--manual',))
        helper.symlink_to(disk)
        run('RMA71',True)
        helper.unlink()
        helper.write_text('#!/bin/sh\nexit 1\n')
        run('RMA71',True)
        assert not work.exists() and disk.read_bytes()==original and log.read_text()=='prior run'
        helper.write_text('#!/bin/sh\nset -eC\ncat > "$1"\necho boot >> "$1"\n')
        for name in ('RMA71','Control71','Compare71','Manual71'):
            if name=='Manual71':
                tool.write_bytes(b'helper')
            run(name)
            marker='Watching '+name+(' 0' if name=='Control71' else ' 1')
            wait_for(lambda: log.exists() and marker in log.read_text())
            assert 'Machine SA110/128' in log.read_text()
            extra='[--hd5]['+str(tool)+']' if name=='Manual71' else ''
            assert '[--hd4]['+str(copy)+']'+extra+'['+str(rom)+']' in log.read_text()
            assert copy.read_bytes()==original+(b'boot\n' if name in ('RMA71','Control71') else b'')
            run('RMA71',True)
            run('Stop')
            wait_for(lambda: 'HPS exit=0' in log.read_text() and not work.exists())
            assert (control/(name+'.log')).read_bytes()==log.read_bytes()
            assert disk.read_bytes()==original
        assert {'prior run','prior log tail'} <= {p.read_text() for p in control.glob('Before.*/RiscPC*.log')}
        assert not list(temp.glob('rpc-compare71.*'))
    finally:
        (temp/'CORENAME').write_text('MENU')
    print('PASS: RMA71, Control71, Compare71, Manual71, isolated boot, fallback, locks and logs')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        exercise(Path(__file__).resolve().parent,Path(tmp))
