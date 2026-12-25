# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the 77 launchers, supervisor and CPU-mask fallback without real hardware."""
import os
from pathlib import Path
import subprocess as sp
import tempfile
from test_menu import STUB, wait_for

# Model the two physical cores and a CPU1-only inherited mask. Intercept
# both syscalls so that the test cannot change the host's scheduling.
MOCK = r'''
#include <stdlib.h>
#include <assert.h>
#include <sys/syscall.h>
static long simulated_mask(int operation, int pid, size_t size, unsigned long *value)
{
    static unsigned calls;
    static unsigned long state=2;
    const char *sim=getenv("AFF_TEST");
    assert(pid==0 && sim);
    if (operation==SYS_sched_setaffinity) {
        assert(size==sizeof(unsigned long) && (*value==1 || *value==3));
        dprintf(STDOUT_FILENO,"SET=%lu\n",*value);
        ++calls;
        if (!strcmp(sim,"deny") || (!strcmp(sim,"deny-first") && calls==1)) return -1;
        state=!strcmp(sim,"restrict") ? 2 : *value;
        return 0;
    }
    assert(operation==SYS_sched_getaffinity && size>=sizeof(unsigned long));
    if (!strcmp(sim,"noget")) return -1;
    *value=state;
    return sizeof(unsigned long);
}
#define syscall simulated_mask
#include "rpc_menu.h"
#undef syscall
'''


def exercise(src, root):
    media, temp = root/'media/fat', root/'tmp'
    folder = media/'games/RiscPC'
    control = folder/'Compare77'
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
    helper = control/'auto77'

    def rewrite(s):
        return (s.replace('/tmp/',str(temp)+'/').replace('/media/fat',str(media))
                .replace('/dev/mem',str(temp/'ddr')).replace('/proc/iomem',str(temp/'iomem'))
                .replace('/dev/MiSTer_cmd',str(temp/'command')).replace('sleep 6','true')
                .replace('sleep 3','true'))

    def run(name, fail=False, args=(), sim=''):
        env = dict(os.environ,RISCPC_RESERVE='0',RISCPC_STREAM_STM='0', RISCPC_STREAM_LOAD='0',
                   RISCPC_LEGACY_FLYBACK='1', RISCPC_RGB332='1', RISCPC_BASE74='1', RISCPC_TEST75='1', RISCPC_TEST74='1', RISCPC_CADENCE='1', RISCPC_STREAM='0',
                   RISCPC_CPU='ARM610',RISCPC_RAM_MB='256',RISCPC_TEST76='1',
                   RISCPC_PIN77='1',RISCPC_BASE77='1',RISCPC_IRQ77='0',RISCPC_JIT77='0',
                   RISCPC_CLOCK='libc',RISCPC_BOOT_POLL='0', AFF_TEST=sim)
        result = sp.run(['sh',str(scripts/('RiscPC_'+name+'.sh')),*args],
                        env=env,capture_output=True,timeout=8,text=True)
        assert bool(result.returncode)==fail,(name,result.stdout,result.stderr)

    guest = STUB.replace('#include "rpc_menu.h"', MOCK)
    guest = guest.replace('    puts("Watching");', r'''
    if (argc!=4 || strcmp(argv[1],"--hd4")) return 5;
    if (strcmp(getenv("RISCPC_RMA_TRACE"),"1") ||
        strcmp(getenv("RISCPC_REWATCH"),"1") ||
        strcmp(getenv("RISCPC_RESERVE"),"1")) return 6;
    if (strcmp(getenv("RISCPC_STREAM_STM"),"1") || getenv("RISCPC_STREAM")) return 7;
    if (strcmp(getenv("RISCPC_SVGA73"),"1")) return 8;
    if (strcmp(getenv("RISCPC_TEST77"),"1")) return 9;
    if (getenv("RISCPC_TEST75") || getenv("RISCPC_BASE74") || getenv("RISCPC_TEST74") || getenv("RISCPC_LEGACY_FLYBACK")) return 11;
    if (getenv("RISCPC_TEST76") || getenv("RISCPC_RGB332") || getenv("RISCPC_CADENCE") ||
        getenv("RISCPC_IRQ77") || getenv("RISCPC_JIT77") ||
        getenv("RISCPC_CLOCK") || getenv("RISCPC_BOOT_POLL")) return 10;
    const char *n=getenv("RISCPC_TRACE_NAME");
    const char *pin=getenv("RISCPC_PIN77"), *base=getenv("RISCPC_BASE77");
    if (strcmp(n,"Pin77") ? !!pin : (!pin || strcmp(pin,"1"))) return 12;
    if (strcmp(n,"Control77") ? !!base : (!base || strcmp(base,"1"))) return 13;
#ifdef RPC_CHAIN76
    if (!base) return 14;
#else
    if (base) return 15;
#endif
    if (base) for (int i=0;i<600;++i) printf("%01023d\n",i);
    const char *c=getenv("RISCPC_MONITOR");
    printf("Watching %s %s %s\n",getenv("RISCPC_TRACE_NAME"),getenv("RISCPC_STREAM_LOAD"),c ? c : "auto");''')
    (root/'stub.c').write_text(rewrite(guest))
    for f in ('rpc_menu.h', 'rpc_osd.h', 'RiscPC.sh', 'Scripts/RiscPC_Stop.sh',
              'Scripts/RiscPC_RMA77.sh','Scripts/RiscPC_VGA77.sh',
              'Scripts/RiscPC_Pin77.sh','Scripts/RiscPC_Control77.sh'):
        dst = (root if f.endswith('.h') else media)/f
        data=rewrite((src/f).read_text())
        if f=='rpc_menu.h':
            data=data.replace('#if defined(__arm__) && defined(SYS_sched_setaffinity)',
                              '#if defined(SYS_sched_setaffinity)')
        dst.write_text(data)
    exe = media/'riscpc-desktop'
    build=['gcc','-std=gnu11','-Wall','-Werror','-O2','stub.c','-o']
    sp.run([*build,str(exe)],cwd=root,check=True)
    (control/'cpu77').write_bytes(exe.read_bytes())
    try:
        run('RMA77',True)
        (temp/'CORENAME').write_text('MENU')
        run('VGA77',True)
        run('VGA77',True,('--manual',))
        run('Pin77',True,('--control',))
        run('Control77',True,('--vga',))
        run('RMA77',True,('--palette',))
        helper.symlink_to(disk)
        run('RMA77',True)
        helper.unlink()
        helper.write_text('#!/bin/sh\nexit 1\n')
        run('RMA77',True)
        assert not work.exists() and disk.read_bytes()==original and log.read_text()=='prior run'
        helper.write_text('#!/bin/sh\nset -eC\ncat > "$1"\necho "boot$2" >> "$1"\n')
        # A missing control executable must never silently run cpu77 instead.
        run('Control77',True)
        sp.run([*build,str(control/'ctrl77'),'-DRPC_CHAIN76'],cwd=root,check=True)
        for name,sim,effective in (
                ('RMA77','','0,1'), ('VGA77','','0,1'), ('Control77','','0,1'),
                ('Pin77','','0'), ('Pin77','deny-first','0,1'),
                ('Pin77','restrict','1'), ('Pin77','noget','unknown'),
                ('Pin77','deny','1'), ('RMA77','restrict','1')):
            (temp/'CORENAME').write_text('Menu\n')
            run(name,sim=sim)
            def request():
                try: data=os.read(fd,256)
                except BlockingIOError: return False
                assert data==f'load_core {control}/RiscPC.rbf\n'.encode(),data
                return True
            wait_for(request)
            run('RMA77',True)
            (temp/'CORENAME').write_text('RiscPC')
            marker='Watching '+name+(' 1 1' if name!='VGA77' else ' 1 auto')
            wait_for(lambda: log.exists() and marker in log.read_text())
            requested='0' if name=='Pin77' else '0,1'
            line=f'Affinity77 requested={requested} effective={effective} fallback={int(bool(sim))} profile={name}'
            lines=log.read_text().splitlines()
            assert [s for s in lines if s.startswith('Affinity77')]==[line],lines[:5]
            masks=['SET=1'] if name=='Pin77' else ['SET=3']
            if name=='Pin77' and sim:
                masks.append('SET=3')
            assert [s for s in lines if s.startswith('SET=')]==masks
            assert 'Machine SA110/128' in log.read_text()
            assert '[--hd4]['+str(copy)+']['+str(rom)+']' in log.read_text()
            assert copy.read_bytes()==original+(b'boot--svga\n' if name!='VGA77' else b'boot\n')
            run('RMA77',True)
            run('Stop')
            wait_for(lambda: 'HPS exit=0' in log.read_text() and not work.exists())
            assert (control/(name+'.log')).read_bytes()==log.read_bytes()
            if name=="Control77": assert log.stat().st_size>512*1024
            assert disk.read_bytes()==original
        assert {'prior run','prior log tail'} <= {p.read_text() for p in control.glob('Before.*/RiscPC*.log')}
        assert not list(temp.glob('rpc-compare77.*'))
    finally:
        os.close(fd)
        (temp/'CORENAME').write_text('MENU')
    print('PASS: RMA77, VGA77, Control77, Pin77, CPU-mask fallback, private RBF, boot, locks and logs')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        exercise(Path(__file__).resolve().parent,Path(tmp))
