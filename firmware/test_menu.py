#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Native mock of MiSTer Main and the foreground HPS payload. No devices or ROM."""
import fcntl
import os
from pathlib import Path
import subprocess as sp
import tempfile
import time

# Compile the actual launcher with a temporary root. The child is only an
# argument recorder and a stand-in for HDMI's normal soft-stop handler.
STUB = r'''
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
static int hdmi_core(void)
{
    FILE *f = fopen("/tmp/CORENAME","r");
    if (!f) return 0;
    char name[64] = {0};
    int ok = fgets(name,sizeof name,f) != NULL;
    fclose(f);
    name[strcspn(name,"\r\n")] = 0;
    return ok && !strcasecmp(name,"RiscPC");
}
#include "rpc_menu.h"
static volatile sig_atomic_t stopped;
static void handle(int sig) { (void)sig; stopped=1; }
int main(int argc,char **argv)
{
    if (argc>=2 && !strncmp(argv[1],"--menu-",7)) return rpc_menu(argc,argv);
    for (int i=1;i<argc;i++) printf("[%s]",argv[i]);
    puts("");
    if (!strcmp(argv[1],"--check-ide")) {
        for (int i=2;i<argc;i++) if (access(argv[i],R_OK)) return 1;
        return 0;
    }
    if (!strcmp(argv[argc-1],"--benchmark")) {
        printf("PASS: synthetic MIPS=%d\n",argc);
        return 0;
    }
    if (!strcmp(argv[1],"--ram-test")) { puts("RAM tested"); return 0; }
    if (!strcmp(argv[1],"--check-profile")) return access(argv[2],R_OK)!=0;
    if (!hdmi_core()) return 2;
    printf("Machine %s/%s\n",getenv("RISCPC_CPU"),getenv("RISCPC_RAM_MB"));
    signal(SIGTERM,handle);
    if (!access("/tmp/large",F_OK)) {
        for (int n=0;n<15000;n++)
            puts("Example of ongoing Live CPU and video stats.");
    }
    if (getenv("RISCPC_MONITOR") && getenv("RISCPC_STRIDE") && getenv("RISCPC_AUDIO_GAIN"))
        printf("Profile %s %s %s\n",getenv("RISCPC_MONITOR"),getenv("RISCPC_STRIDE"),getenv("RISCPC_AUDIO_GAIN"));
    puts("Watching");
    fflush(stdout);
    while (!stopped && hdmi_core()) usleep(10000);
    puts("Disk flushed");
    return 0;
}
'''

def wait_for(test):
    deadline = time.monotonic() + 4
    while time.monotonic() < deadline:
        if test():
            return
        time.sleep(0.01)
    raise AssertionError('Menu timeout')

def exercise(src, root):
    media, temp = root / 'media/fat', root / 'tmp'
    folder = media / 'games/RiscPC'
    core, fifo = temp / 'CORENAME', root / 'dev/MiSTer_cmd'
    log, prev = folder/'RiscPC.log',folder/'RiscPC.prev.log'
    for d in (temp, folder, fifo.parent, media/'_Computer', media/'Scripts'):
        d.mkdir(parents=True,exist_ok=True)
    (media/'_Computer/RiscPC.rbf').touch()
    core.write_text('MENU')
    (folder/'RISCOS.ROM').write_bytes(b'No ROM')
    def rewrite(s):
        return (s.replace('/tmp/',str(temp)+'/').replace('/media/fat',str(media))
                .replace('/dev/MiSTer_cmd',str(fifo)))
    (root/'stub.c').write_text(rewrite(STUB))
    (root/'rpc_menu.h').write_text(rewrite((src/'rpc_menu.h').read_text()))
    sp.run(['gcc','-std=gnu11','-Wall','-Werror','-O2','stub.c','-o',str(media/'riscpc-desktop')],
           check=True,cwd=root)
    for f in [src/'RiscPC.sh', *sorted((src/'Scripts').glob('RiscPC_*.sh'))]:
        text = f.read_bytes()
        assert b'\r' not in text
        sp.run(['sh','-n',str(f)],check=True)
        dst = media / f.relative_to(src)
        dst.write_text(rewrite(text.decode()).replace('sleep 10','true').replace('sleep 3','true').replace('sleep 6','true'))
    def action(name, *args, fail=False):
        shell = (media/'Scripts'/('RiscPC_'+name+'.sh')) if name else media/'RiscPC.sh'
        r=sp.run(['sh',str(shell),*args],capture_output=True,timeout=4)
        assert bool(r.returncode)==fail, (r.returncode,r.stdout,r.stderr)
        return r.stdout.decode()
    def finish():
        wait_for(lambda: log.exists() and 'HPS exit=0' in log.read_text())
        assert 'Disk flushed' in log.read_text()
    def expect(leaf, demo='', rom='RISCOS.ROM'):
        wait_for(lambda: log.exists() and 'Watching' in log.read_text())
        drives = '[--hd4]['+str(folder/leaf)+']'
        if demo: drives+='[--hd5]['+str(folder/demo)+']'
        assert drives+'['+str(folder/rom)+']' in log.read_text(),log.read_text()[-300:]
    action('RAMtest')
    assert 'RAM tested' in (folder/'RAMtest.log').read_text()
    action('Start',fail=True)
    action('Editors',fail=True)
    (folder/'HD4.hdf').touch()
    action('Demos',fail=True)
    assert '[--reference][--benchmark]' in action('', '--reference','--benchmark')
    assert '[--burst][--benchmark]' in action('', '--benchmark','--burst')
    assert '[--decoded][--benchmark]' in action('', '--decoded','--benchmark')
    action('', '--reference','--burst',fail=True)
    action('', '--decoded','--burst',fail=True)
    action('', '--decoded','--reference',fail=True)
    assert 'fehlt' in action('Result')
    log.write_text('Live steps=200 MIPS=27.00\n')
    assert 'keine 30s' in action('Result')
    sample = 'Desktop window ms=30001 steps=299709990 MIPS=9.990 native=82.1% ACK_fps=60.00 polls=4 input=7 screen=640x480/8\n'
    log.write_text(sample.replace('9.990','12.120') + sample + 'Desktop window ms=40000 steps=12')
    report = action('Result')
    assert '9.990 MIPS' in report and '82.1%' in report and '12.120' not in report
    assert 'Unter 15 MIPS' in report
    for ms,steps,passed in [(30000,449999999,False), (30000,450000000,True),
                            (30001,450000000,False), (30001,450015000,True)]:
        window=sample.replace('9.990','15.000').replace('30001',str(ms)).replace('299709990',str(steps))
        log.write_text(window + sample.replace('30001','29999') + sample.replace('299709990','?')
                       + sample.replace('640x480/8','320x256/8') + sample[:-6])
        report=action('Result')
        assert '15.000 MIPS' in report and ('15 MIPS erreicht' in report)==passed
        assert ('Unter 15 MIPS' in report)!=passed
    print('PASS: desktop goal from guest instructions and elapsed time before rounding')
    silent = sample.replace('input=7','input=0')
    log.write_text(silent.replace('9.990','8.204') + silent +
                   silent.replace('9.990','15.200').replace('299709990','456015200') +
                   sample.replace('9.990','7.040'))
    report=action('Result')
    assert '8.204' not in report and 'Ohne Eingaben' in report
    assert report.index('7.040') < report.index('15.200') < report.index('9.990')
    assert '15.200 MIPS  15 MIPS erreicht' in report and '9.990 MIPS  Unter 15 MIPS' in report
    print('PASS: last two input-free samples survive shutdown activity')
    header='RiscPC v0.0.56 / RPCEmu SA-110 / 128 MiB RAM / 2 MiB VRAM / HDMI\n'
    idle=silent.replace('polls=4','polls=0').replace('9.990','15.000').replace('299709990','450015000')
    for delta,goal in [(-1,'Unter 15 MIPS'),(0,'15 MIPS erreicht')]:
        log.write_text(header + 2*idle + idle.replace('450015000',str(450015000+delta)) + sample)
        report=action('Result')
        assert 'v0.0.56 SA-110 128 MiB' in report and 'im Mittel 15.000 MIPS' in report
        assert 'Desktop-Ziel  '+goal in report
    for gap in [header,silent,sample]:
        log.write_text(header+2*idle+gap+idle)
        assert 'im Mittel' not in action('Result')
    print('PASS: three-window target uses exact counts, survives shutdown, resets across sessions')
    log.unlink()
    print('PASS: last complete desktop window, partial log and missing log')
    action('', '--gain=3', fail=True)
    scores = action('Benchmark')
    assert 'v0.0.56    2 MIPS' in scores and 'Burst 47   3 MIPS' in scores and '0.67x' in scores
    assert '[--burst][--benchmark]' in (folder/'Benchmark.log').read_text()
    print('PASS: CLI options, default and burst, missing and invalid disks')
    with (temp/'icebird-live.lock').open('w') as active:
        fcntl.flock(active,fcntl.LOCK_EX)
        action('Start',fail=True)
        action('Benchmark',fail=True)
    os.mkfifo(fifo)
    fd=os.open(fifo,os.O_RDWR|os.O_NONBLOCK)
    try:
        # Simulates Main reading its FIFO after the launcher script returns.
        action('Start')
        def read_load():
            try: data=os.read(fd,256)
            except BlockingIOError: return False
            assert data==f'load_core {media}/_Computer/RiscPC.rbf\n'.encode()
            return True
        wait_for(read_load)
        assert 'Watching' not in log.read_text()
        action('Start',fail=True)
        core.write_text('RiscPC')
        expect('HD4.hdf')
        action('Start',fail=True)
        action('Benchmark',fail=True)
        action('Stop')
        finish()
        assert 'Kein aktiver' in action('Stop')
        assert 'Machine SA110/128' in log.read_text()
        action('256',fail=True)
        for args in [('--model=600','--decoded'), ('--model=700','--ram=256'),
                     ('--ram=128','--ram=256'), ('--ram=192',), ('--model=bad',)]:
            action('',*args,fail=True)
        for script,profile,rom in [('600','ARM610/128','RISCOS.ROM'),
                                   ('700','ARM710/128','RISCOS700.ROM'),
                                   ('600','ARM610/128','RISCOS600.ROM'),
                                   ('256','SA110/256','RISCOS256.ROM'),
                                   ('Start','SA110/128','RISCOS.ROM')]:
            (folder/rom).write_bytes(b'No ROM')
            action(script)
            expect('HD4.hdf',rom=rom)
            assert 'Machine '+profile in log.read_text()
            action('Stop')
            finish()
            if script!='Start':
                snap=folder/f'RiscPC-{script}.log'
                wait_for(lambda: snap.exists() and snap.read_bytes()==log.read_bytes())
        print('PASS: ARM610/710 and SA110 profiles, RAM test, ROM selection and safe defaults')
        action('Burst')
        expect('HD4.hdf')
        assert '[--burst][--hd4]' in log.read_text()
        action('Stop')
        finish()
        (folder/'HD4-46.hdf').touch()
        (folder/'Demos.hdf').touch()
        action('Demos')
        expect('HD4-46.hdf','Demos.hdf')
        assert 'Disk flushed' in prev.read_text()
        assert not read_load()
        core.write_text('MENU')
        finish()
        demo=folder/'RiscPC-Demos.log'
        overscan=folder/'RiscPC-Overscan.log'
        wait_for(lambda: demo.exists())
        assert demo.read_bytes()==log.read_bytes()
        core.write_text('RiscPC')
        action('Overscan')
        expect('HD4-46.hdf')
        assert 'Profile 1 auto 2' in log.read_text() and '[--hd5]' not in log.read_text()
        action('Stop')
        finish()
        wait_for(lambda: overscan.exists())
        assert overscan.read_bytes()==log.read_bytes()
        assert 'Demos.hdf' in demo.read_text()
        assert not list(folder.glob('.rpc-*'))
        core.write_text('MENU')
        print('PASS: Overscan with gain and independent copies of both session logs')
        print('PASS: exact load_core, no duplicate, launch from deleted temporary executable, soft stop and core change')
        time.sleep(.04)
        (folder/'Editors.hdf').write_bytes(bytes(3542)+b'Editors   ')
        action('Wait')
        assert not read_load()
        action('Stop')
        assert 'cancelled' in log.read_text()
    finally: os.close(fd)
    # A FIFO without a reader cannot block. Wait for a manual selection.
    action('Editors')
    wait_for(lambda: 'manually' in log.read_text())
    core.write_text('RiscPC\n')
    expect('Editors.hdf')
    action('Stop')
    finish()
    print('PASS: no-reader FIFO, manual option and cancellation, editor disc selected explicitly')
    fifo.unlink()
    fifo.write_text('do not write')
    core.write_text('MENU')
    (temp/'large').touch()
    action('Start')
    wait_for(lambda: 'manually' in log.read_text())
    assert fifo.read_text()=='do not write'
    core.write_text('RiscPC')
    wait_for(lambda: 'Watching' in log.read_text())
    action('Stop')
    finish()
    assert 0<log.stat().st_size<=513*1024 and 500*1024<prev.stat().st_size<=513*1024
    assert not list(temp.glob('riscpc51.*'))
    print('PASS: no writes to non-FIFO targets, bounded logs, temporary files removed')

if __name__ == '__main__':
    here = Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory() as temp:
        exercise(here,Path(temp))
