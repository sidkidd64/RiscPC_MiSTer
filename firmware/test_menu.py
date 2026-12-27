#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Native mock of MiSTer Main and the foreground HPS payload. No devices or ROM."""
import fcntl
import mmap
import os
from pathlib import Path
import struct
import subprocess as sp
import tempfile
import threading
import time

# Compile the actual launcher with a temporary root. The child is only an
# argument recorder and a stand-in for HDMI's normal soft-stop handler.
STUB = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
enum { IB_BASE=0, IB_ID=0x52504346, IB_HEADER=16 };
static int hdmi_check_ram(FILE *f) { (void)f; return 1; }
static inline void hdmi_fence(void) { __sync_synchronize(); }
static unsigned long long hdmi_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (unsigned long long)t.tv_sec*1000 + t.tv_nsec/1000000;
}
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
    if (!access("/tmp/guest-fail",F_OK)) return 3;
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
    while (!stopped && hdmi_core() && unlink("/tmp/guest-stop")) usleep(10000);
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

def wait_log(log, marker):
    # Rotation renames RiscPC.log before opening its replacement. Even
    # an exists() check can race with rename while the large guest writes.
    def contains():
        try:
            return marker in log.read_text()
        except FileNotFoundError:
            return False
    wait_for(contains)

def menu_unlocked(temp):
    fd = os.open(temp/'riscpc48-menu.fifo',os.O_RDWR|os.O_NONBLOCK)
    try:
        fcntl.flock(fd,fcntl.LOCK_EX|fcntl.LOCK_NB)
        return True
    except BlockingIOError: return False
    finally: os.close(fd)

def exercise_osd(root, action, read_load, expect, finish):
    temp, folder = root/'tmp', root/'media/fat/games/RiscPC'
    core, log = temp/'CORENAME', folder/'RiscPC.log'
    with (temp/'ddr').open('w+b') as f:
        f.truncate(4096)
        ddr = mmap.mmap(f.fileno(),4096)
    # One immutable pair per Start edge. Begin with a stale request, then
    # exercise the 8-bit sequence wrap while the same supervisor is running.
    command = (253,0)
    done = threading.Event()
    def heartbeat():
        tick = 0
        while not done.is_set():
            seq, selector = command
            tick = (tick+1) & 255
            struct.pack_into('<4I',ddr,0,tick<<24,0x52504346,
                             tick<<24 | seq<<16 | selector,0x52504350)
            done.wait(.015)
    def press(cpu=0,boot=0,data=0):
        nonlocal command
        command = ((command[0]+1) & 255, cpu | boot<<2 | data<<4)
        wait_for(lambda: ddr[10] == command[0])
    def status(code):
        # Require a fresh reply from the idle supervisor, not a stale word
        # left by an earlier selection or the running guest.
        def reply():
            return struct.unpack_from('<I',ddr,17*4)[0]
        old = reply()
        expected = 0x5c000000 | command[0]<<8 | code
        def matches():
            word = reply()
            return word != old and word & 0xff00ffff == expected
        try: wait_for(matches)
        except AssertionError:
            raise AssertionError(f'OSD command {command}, expected {code}, got {reply():08x}')
    def guest(cpu,boot,data,profile,disc,demo='',rom='RISCOS.ROM'):
        press(cpu,boot,data)
        def watching():
            try: text = log.read_text()
            except FileNotFoundError: return False
            return 'Watching' in text and 'HPS exit=' not in text
        wait_for(watching)
        expect(disc,demo,rom)
        assert 'Machine '+profile in log.read_text()
    def shutdown():
        (temp/'guest-stop').touch()
        finish()
        status(0)

    for leaf in ('HD4.hdf','HD4-46.hdf','Demos.hdf','RISCOS.ROM','RISCOS600.ROM','RISCOS256.ROM'):
        (folder/leaf).unlink()
    previous = log.read_bytes()
    worker = threading.Thread(target=heartbeat)
    worker.start()
    try:
        # Main reads the FIFO only after the script has returned. No media
        # should be required to load the core or use the selection screen.
        action('', '--menu-osd', '--model=600', fail=True)
        action('Start')
        wait_for(read_load)
        action('Start',fail=True)
        core.write_text('RiscPC')
        status(0)
        (folder/'HD4.hdf').touch()
        press()
        status(1)
        (folder/'RISCOS.ROM').write_bytes(b'No ROM')
        status(1)  # inserting media cannot retrigger a failed request
        press(boot=2)
        status(2)
        press(data=1)
        status(3)
        (folder/'Editors.hdf').write_bytes(bytes(3542)+b'Wrong     ')
        press(boot=3)
        status(2)
        (folder/'Editors.hdf').write_bytes(bytes(3542)+b'Editors   ')
        press(cpu=3)
        status(1)  # 256 MiB must not fall back to the default ROM
        assert log.read_bytes() == previous and (folder/'OSD.log').stat().st_size
        assert not read_load()
        print('PASS: detached OSD launch without media, stale Start ignored, errors and sequence wrap')

        (folder/'Demos.hdf').touch()
        guest(0,0,1,'SA110/128','HD4.hdf','Demos.hdf')
        action('Start',fail=True)
        action('', '--menu-start',fail=True)
        press(cpu=2)  # a Start during the guest must not queue another guest
        shutdown()
        assert 'Machine SA110/128' in log.read_text()
        (folder/'HD4-46.hdf').touch()
        (folder/'Pouet.hdf').touch()
        (folder/'HD5.hdf').touch()
        # VIDC capability in the snapshot must not change drive or CPU.
        guest(0x81,1,2,'ARM610/128','HD4.hdf','Pouet.hdf')
        shutdown()
        (folder/'RISCOS600.ROM').write_bytes(b'600')
        guest(1,2,0,'ARM610/128','HD4-46.hdf',rom='RISCOS600.ROM')
        shutdown()
        guest(2,3,3,'ARM710/128','Editors.hdf','HD5.hdf','RISCOS700.ROM')
        shutdown()
        (folder/'RISCOS256.ROM').write_bytes(b'256')
        guest(3,0,0,'SA110/256','HD4-46.hdf',rom='RISCOS256.ROM')
        shutdown()
        (temp/'guest-fail').touch()
        press()
        status(4)
        (temp/'guest-fail').unlink()
        guest(0,0,0,'SA110/128','HD4-46.hdf')
        shutdown()
        action('Stop')
        assert 'Kein aktiver' in action('Stop')
        print('PASS: OSD profiles, ROM fallback, all drive choices, clean guest stop, retry and no queued starts')

        previous = log.read_bytes()
        action('Start')
        status(0)
        assert log.read_bytes() == previous and not read_load()
        core.write_text('MENU')
        wait_for(lambda: menu_unlocked(temp))
        assert 'Kein aktiver' in action('Stop')
        print('PASS: OSD supervisor restarts without replay and exits on core change')
    finally:
        done.set()
        worker.join()
        ddr.close()
        core.write_text('MENU')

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
    (temp/'iomem').touch()
    def rewrite(s):
        return (s.replace('/tmp/',str(temp)+'/').replace('/media/fat',str(media))
                .replace('/dev/mem',str(temp/'ddr')).replace('/proc/iomem',str(temp/'iomem'))
                .replace('/dev/MiSTer_cmd',str(fifo)))
    (root/'stub.c').write_text(rewrite(STUB))
    for header in ['rpc_menu.h', 'rpc_osd.h']:
        (root/header).write_text(rewrite((src/header).read_text()))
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
        wait_log(log, 'HPS exit=0')
        assert 'Disk flushed' in log.read_text()
    def expect(leaf, demo='', rom='RISCOS.ROM'):
        wait_log(log, 'Watching')
        drives = '[--hd4]['+str(folder/leaf)+']'
        if demo: drives+='[--hd5]['+str(folder/demo)+']'
        assert drives+'['+str(folder/rom)+']' in log.read_text(),log.read_text()[-300:]
    action('RAMtest')
    assert 'RAM tested' in (folder/'RAMtest.log').read_text()
    action('', '--menu-start',fail=True)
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
    assert 'Desktop-Ziel' not in report and 'Noch keine 3' in report
    for ms,steps,passed in [(30000,449999999,False), (30000,450000000,True),
                            (30001,450000000,False), (30001,450015000,True)]:
        window=sample.replace('9.990','15.000').replace('30001',str(ms)).replace('299709990',str(steps))
        measured=window.replace('polls=4 input=7','polls=0 input=0')
        log.write_text(3*measured + sample.replace('30001','29999') + sample.replace('299709990','?')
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
    assert '8.204' not in report and 'Einzelwerte ohne Eingaben' in report
    assert report.index('7.040') < report.index('15.200') < report.index('9.990')
    assert '15.200 MIPS' in report and '9.990 MIPS' in report
    assert '15 MIPS erreicht' not in report and 'Desktop-Ziel' not in report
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
    profile = ("CPU profile ms=20000 samples=1000 polls=0 input=0 complete=1 quiet=1\n"
               "CPU samples jit_grant=195 jit_body=300 chain=470 dispatch=20 decoded=15 compile=0 cpu_other=0 host=0\n")
    log.write_text(header + profile + 3*idle)
    report=action('Result')
    assert "CPU-Profil (1000 Stichproben)\nBlockverkettung 47.0%\nUebriger JIT-Code 30.0%" in report
    assert "im Mittel 15.000 MIPS" in report
    for bad in (profile.replace('chain=470','chain=469'), profile.replace('input=0','input=2'),
                profile.replace('quiet=1','quiet=0'), profile.replace('ms=20000','ms=19999'),
                profile.replace('host=0','compile=0'),profile[:-5],profile+header):
        log.write_text(header + bad + 3*idle)
        assert 'Stichproben' not in action('Result')
    print('PASS: top two CPU sample groups, rejected interrupted or inconsistent profiles')
    log.unlink()
    print('PASS: last complete desktop window, partial log and missing log')
    action('', '--gain=3', fail=True)
    scores = action('Benchmark')
    assert 'v0.0.73    2 MIPS' in scores and 'Burst 47   3 MIPS' in scores and '0.67x' in scores
    assert '[--burst][--benchmark]' in (folder/'Benchmark.log').read_text()
    print('PASS: CLI options, default and burst, missing and invalid disks')
    with (temp/'icebird-live.lock').open('w') as active:
        fcntl.flock(active,fcntl.LOCK_EX)
        action('', '--menu-start',fail=True)
        action('Benchmark',fail=True)
    os.mkfifo(fifo)
    fd=os.open(fifo,os.O_RDWR|os.O_NONBLOCK)
    try:
        # Simulates Main reading its FIFO after the launcher script returns.
        action('', '--menu-start')
        def read_load():
            try: data=os.read(fd,256)
            except BlockingIOError: return False
            assert data==f'load_core {media}/_Computer/RiscPC.rbf\n'.encode()
            return True
        wait_for(read_load)
        assert 'Watching' not in log.read_text()
        action('', '--menu-start',fail=True)
        core.write_text('RiscPC')
        expect('HD4.hdf')
        action('', '--menu-start',fail=True)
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
                                   ('','SA110/128','RISCOS.ROM')]:
            (folder/rom).write_bytes(b'No ROM')
            if script: action(script)
            else: action('', '--menu-start')
            expect('HD4.hdf',rom=rom)
            assert 'Machine '+profile in log.read_text()
            action('Stop')
            finish()
            if script:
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
        # A core change exits asynchronously. The final log is renamed
        # before fsync and before the supervisor releases its FIFO.
        wait_for(lambda: menu_unlocked(temp))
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
        exercise_osd(root,action,read_load,expect,finish)
    finally: os.close(fd)
    # A FIFO without a reader cannot block. Wait for a manual selection.
    action('Editors')
    wait_log(log, 'manually')
    core.write_text('RiscPC\n')
    expect('Editors.hdf')
    action('Stop')
    finish()
    print('PASS: no-reader FIFO, manual option and cancellation, editor disc selected explicitly')
    fifo.unlink()
    fifo.write_text('do not write')
    core.write_text('MENU')
    (temp/'large').touch()
    action('', '--menu-start')
    wait_log(log, 'manually')
    assert fifo.read_text()=='do not write'
    core.write_text('RiscPC')
    wait_log(log, 'Watching')
    action('Stop')
    finish()
    assert 0<log.stat().st_size<=513*1024 and 500*1024<prev.stat().st_size<=513*1024
    assert not list(temp.glob('riscpc51.*'))
    print('PASS: no writes to non-FIFO targets, bounded logs, temporary files removed')

if __name__ == '__main__':
    here = Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory() as temp:
        exercise(here,Path(temp))
