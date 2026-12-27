#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Isolated foreground attach test. Simulate DDR, MiSTer main and the guest."""
import mmap
import os
from pathlib import Path
import struct
import subprocess as sp
import tempfile
import threading
import time
from test_menu import STUB, menu_unlocked, wait_for


HERE = Path(__file__).resolve().parent
CONTROL = os.getenv('ICEBIRD_CONTROL83') == '1'
ALT = os.getenv('ICEBIRD_ALT86') == '1'
BASE86 = os.getenv('ICEBIRD_BASE85') == '1'
RMA = 'Control87' if BASE86 else 'NoWatch87' if CONTROL else 'Alt87' if ALT else 'RMA87'
PROFILE = 'ControlP87' if BASE86 else 'NoWatchP87' if CONTROL else 'AltP87' if ALT else 'Profile87'
OLD, NEW = 0x52504350, 0x52504352
RPCH, RPCW, RPCD = 0x52504348, 0x52504357, 0x52504344
RPCM = 0x5250434d
IDLE, REPLY = 0x5c000000, 17*4
ATTACH = '--menu-attach82'


def build(root):
    # Reuse the same argument recorder as the old launcher, with a record
    # of guest options. The executable never opens a real hardware device.
    stub = STUB.replace('    puts("Watching");', '''
    const char *names[]={"OVERLAY82","SVGA73","MONITOR","PROFILE78","PROFILE79",
                         "PROFILE80","TRACE_NAME","TEST82","STREAM_LOAD","STREAM_STM","FLOPPY87","MDF87","MIDI88",NULL};
    for (unsigned i=0;names[i];i++) {
        char var[64];
        snprintf(var,sizeof var,"RISCPC_%s",names[i]);
        const char *v=getenv(var);
        printf("%s=%s\\n",var,v?v:"");
    }
    puts("Watching");''')
    for leaf in ('stub.c','rpc_menu.h','rpc_osd.h'):
        s = stub if leaf=='stub.c' else (HERE/leaf).read_text()
        # Rewrite the real device paths after /tmp so absolute paths in
        # a system temporary directory need no special handling.
        for src, dst in (('/tmp/',str(root/'tmp')+'/'), ('/media/fat',root/'media/fat'),
                         ('/dev/mem',root/'tmp/ddr'), ('/proc/iomem',root/'tmp/iomem'),
                         ('/dev/MiSTer_cmd',root/'dev/MiSTer_cmd')):
            s = s.replace(src,str(dst))
        (root/leaf).write_text(s)
    exe = root/'mock'
    sp.run(['gcc',*(['-DRPC_BASE85'] if BASE86 else ['-DRPC_NO_WATCH83'] if CONTROL else ['-DRPC_ALT86'] if ALT else []),'-std=gnu11','-Wall','-Werror','-O2','stub.c','-o',exe],check=True,cwd=root)
    return exe


def exercise(root):
    tmp, media = root/'tmp', root/'media/fat/games/RiscPC'
    core, fifo = tmp/'CORENAME', root/'dev/MiSTer_cmd'
    live, log = media/'Icebird', media/'RiscPC.log'
    for path in (tmp,live,media/'Bench81',fifo.parent):
        path.mkdir(parents=True)
    (tmp/'iomem').touch()
    core.write_text('MENU')
    log.write_text('Previous session\n')
    os.mkfifo(fifo)
    fd = os.open(fifo,os.O_RDONLY|os.O_NONBLOCK)
    with (tmp/'ddr').open('w+b') as f:
        f.truncate(4096)
        ddr=mmap.mmap(f.fileno(),4096)
    exe = build(root)
    env={k:v for k,v in os.environ.items() if not k.startswith('RISCPC_')}
    cmd = [NEW,0xc080,253,0]
    done = threading.Event()
    launches = []

    def beat():
        tick = 0
        while not done.is_set():
            version, caps, seq, choice = cmd[:]
            tick = (tick+1) & 255
            # RPCR has six live bits. RPCH uses bits 13:12 for captured
            # disk selectors instead. Make live bits disagree with Start.
            live_choice=(~choice & (0 if version in (RPCD,RPCM) else 1 if version==RPCW else 0x0f if version==RPCH else 0x3f))<<8
            struct.pack_into('<4I',ddr,0,tick<<24,0x52504346,
                             tick<<24 | seq<<16 | caps | live_choice | choice,version)
            done.wait(.013)

    def press(cpu=0,boot=0,data=0,profile=False,floppy=0,auto=0,direct=0,midi=0):
        assert cmd[0]==RPCM or not midi
        assert cmd[0] in (RPCD,RPCM) or not direct
        assert cmd[0] in (RPCW,RPCD,RPCM) or not (floppy or auto)
        assert cmd[0] in (RPCH,RPCW,RPCD,RPCM) or (boot<4 and data<4)
        choice=cpu | (boot&3)<<2 | (data&3)<<4 | int(profile)<<6
        cmd[2:] = [(cmd[2]+1)&255, choice | (boot&4)<<10 | (data&4)<<11 | floppy<<9 | auto<<11 | direct<<8 | midi<<7]
        wait_for(lambda: ddr[10]==cmd[2])

    def no_load():
        try:
            request = os.read(fd,4096)
        except BlockingIOError:
            return
        assert request==b'',request

    def attach():
        p=sp.Popen([exe,ATTACH],env=env,stdout=sp.DEVNULL,stderr=sp.DEVNULL)
        launches.append(p)
        return p

    def command(flag):
        sp.run([exe,'--menu-'+flag],env=env,timeout=10,check=True,capture_output=True)

    def reply():
        return struct.unpack_from('<I',ddr,REPLY)[0]

    def status(code):
        old = reply()
        expected = IDLE | cmd[2]<<8 | code
        try:
            wait_for(lambda: reply()!=old and reply() & 0xff00ffff == expected)
        except AssertionError:
            raise AssertionError((cmd,hex(expected),hex(reply()),log.read_text()[-500:]))
        no_load()

    def guest(cpu=0,boot=0,data=0,profile=False,rom='RISCOS.ROM',sd_boot=None,sd_data=None,
              floppy=0,sd_floppy=None,auto=0,direct=0,midi=0):
        press(cpu,boot,data,profile,floppy,auto,direct,midi)
        def watching():
            try:
                text=log.read_text()
            except FileNotFoundError:
                return False
            return 'Watching' in text and 'HPS exit=' not in text
        wait_for(watching)
        text=log.read_text()
        disk=('HD4-46.hdf','Bench81/HD4-Plus.hdf','HD4.hdf','Editors.hdf',sd_boot)[boot]
        extra=('', 'Demos.hdf','Pouet.hdf','HD5.hdf','RPC-JASDOOM.HDF',sd_data)[data]
        args='[--hd4]['+str(media/disk)+']'
        if data:
            args+='[--hd5]['+str(media/extra)+']'
        assert args+'['+str(media/rom)+']' in text,text
        machine=('SA110/128','ARM610/128','ARM710/128','SA110/256')[cpu]
        assert 'Machine '+machine in text,text
        opts=dict(line.split('=',1) for line in text.splitlines() if line.startswith('RISCPC_'))
        assert opts['RISCPC_FLOPPY87']==('',str(media/'IceModes.adf'),str(sd_floppy))[floppy],opts
        assert opts['RISCPC_MDF87']==('1' if auto else ''),opts
        assert opts['RISCPC_MIDI88']==('1' if midi else ''),opts
        rma=not cpu and boot<2
        assert opts['RISCPC_OVERLAY82']==('write4' if direct else 'rma' if rma else '1'),opts
        for flag in ('SVGA73','TEST82','STREAM_LOAD','STREAM_STM'):
            assert opts['RISCPC_'+flag]=='1',opts
        assert opts['RISCPC_MONITOR']==('1' if rma else ''),opts
        for flag in ('PROFILE78','PROFILE79','PROFILE80'):
            assert opts['RISCPC_'+flag]==('1' if profile else ''),opts
        expected=PROFILE if profile else 'OSD87' if not rma else 'Games87' if boot else RMA
        if data==4:
            expected='JasDoomP87' if profile else 'JasDoom87'
        elif boot==4 or data==5:
            expected='SDP87' if profile else 'SD87'
        elif data==3:
            expected='ArcadeP87' if profile else 'Arcade87'
        assert opts['RISCPC_TRACE_NAME']==expected,opts

    def shutdown(snapshot=None):
        (tmp/'guest-stop').touch()
        wait_for(lambda: 'HPS exit=0' in log.read_text())
        status(0)
        assert 'Disk flushed' in log.read_text()
        if snapshot:
            assert (live/snapshot).read_bytes()==log.read_bytes(),snapshot

    def hdf_slots():
        fat=root/'media/fat'
        config=fat/'config'
        config.mkdir()
        s0,s1=config/'RiscPC.s0',config/'RiscPC.s1'
        boot=fat/'Other images'/'Büro 1.hDf'
        data=media/'Discs'/'Games & demos.HDF'
        jas=media/'RPC-JASDOOM.HDF'
        for path in (boot,data):
            path.parent.mkdir()
            path.write_bytes(bytes(4096))

        def slot(path):
            # Main saves the entire 1024-byte selPath. A shorter choice
            # can leave bytes from the previous selection after the NUL.
            raw=os.fsencode(path)+b'\0'
            assert len(raw)<=1024
            return raw.ljust(1024,b'x')

        def reject(code,**choice):
            before=log.read_bytes()
            press(**choice)
            status(code)
            assert log.read_bytes()==before,choice

        # A preset must never fall back to HD5, even if it is available.
        reject(3,data=4)
        jas.write_bytes(bytes(4096))
        guest(data=4)
        shutdown('JasDoom87.log')
        reject(2,boot=4)
        reject(3,data=5)
        for bad in (5,6,7):
            reject(2,boot=bad)
        for bad in (6,7):
            reject(3,data=bad)

        s0.write_bytes(slot(boot.relative_to(fat)))
        s1.write_bytes(slot(data))
        guest(boot=4,data=5,sd_boot=boot,sd_data=data)
        shutdown('SD87.log')
        guest(boot=4,data=4,sd_boot=boot,profile=True)
        shutdown('JasDoomP87.log')
        guest(boot=4,data=3,sd_boot=boot)
        shutdown('SD87.log')
        s1.write_bytes(slot(data.relative_to(fat)))
        guest(data=5,sd_data=data,profile=True)
        shutdown('SDP87.log')
        # Menu.log is the live supervisor transcript. Preserve every guest snapshot.
        saved={p:p.read_bytes() for p in live.glob('*87.log')}

        # Re-read each slot at Start. Clearing a slot or deleting its
        # selected file must not re-use the last successfully opened path.
        s0.write_bytes(slot(''))
        reject(2,boot=4,data=5)
        s0.write_bytes(slot(boot))
        data.unlink()
        reject(3,boot=4,data=5)
        data.write_bytes(bytes(4096))
        wrong=data.with_suffix('.zip')
        wrong.touch()
        outside=root/'outside.hdf'
        outside.touch()
        alias=fat/'alias.hdf'
        alias.symlink_to(data)
        (fat/'link').symlink_to(data.parent,target_is_directory=True)
        for bad in (b'',b'X'*1024,slot(data)[:-1],slot(data)+b'X',slot(''),
                    slot(wrong),slot(outside),slot('Other images/../games/RiscPC/Discs/'+data.name),
                    slot(alias),slot('link/'+data.name),slot(boot)):
            s1.write_bytes(bad)
            reject(3,boot=4,data=5)
        s1.write_bytes(slot(media/'HD4-46.hdf'))
        reject(3,data=5)
        for path,content in saved.items():
            assert path.read_bytes()==content,path.name
        print('PASS: RPCH preset, independent HDF slots, path checks, ejection and duplicate rejection')

    def floppy_slots():
        fat=root/"media/fat"
        config=fat/"config"
        s1=config/"RiscPC.s1"
        data=media/"Discs"/"Games & demos.HDF"
        boot=fat/"Other images"/"Büro 1.hDf"
        def slot(path):
            # Main saves the entire 1024-byte selPath. A shorter choice
            # can leave bytes from the previous selection after the NUL.
            raw=os.fsencode(path)+b'\0'
            assert len(raw)<=1024
            return raw.ljust(1024,b'x')

        def reject(code,**choice):
            before=log.read_bytes()
            press(**choice)
            status(code)
            assert log.read_bytes()==before,choice

        # Re-attach through the new beacon, with all three slots independent.
        cmd[:]=[RPCW,0xc080,255,0]
        wait_for(lambda: struct.unpack_from('<I',ddr,12)[0]==RPCW)
        status(0)
        s2=config/'RiscPC.s2'
        disc=media/'Discs'/'Risc OS 3.adF'
        reject(5,floppy=1)
        reject(5,floppy=2)
        reject(5,floppy=3)
        (media/'IceModes.adf').write_bytes(bytes(819200))
        reject(5,floppy=1,auto=1,cpu=2)
        reject(5,floppy=2,auto=1)
        guest(floppy=1,data=4,auto=1)
        shutdown('JasDoom87.log')
        s1.write_bytes(slot(data))
        disc.write_bytes(bytes(1638400))
        s2.write_bytes(slot(disc.relative_to(fat)))
        guest(boot=4,data=5,sd_boot=boot,sd_data=data,floppy=2,sd_floppy=disc)
        shutdown('SD87.log')
        guest()
        shutdown()
        disc.write_bytes(bytes(1234))
        reject(5,floppy=2)
        s2.write_bytes(slot(data))
        reject(5,floppy=2)
        s2.write_bytes(slot(disc))
        disc.unlink()
        reject(5,floppy=2)
        print('PASS: RPCW floppy presets, mode boot, stale path, geometry, reset and three SD files')

        # In RPCW bit 8 was a live CPU flag, deliberately high in the
        # previous SA110 runs. Only RPCD may use it for an explicit write.
        cmd[:]=[RPCD,0xc080,253,0]
        wait_for(lambda: struct.unpack_from('<I',ddr,12)[0]==RPCD)
        status(0)
        reject(5,floppy=1,auto=1,direct=1)
        s1.write_bytes(slot(boot))
        reject(3,boot=4,data=5,direct=1)
        s1.write_bytes(slot(data))
        guest(boot=4,data=5,sd_boot=boot,sd_data=data,direct=1)
        shutdown('SD87.log')
        guest(floppy=1,data=4,direct=1)
        shutdown('JasDoom87.log')
        guest(boot=1,direct=1,profile=True)
        shutdown()
        guest(cpu=1,boot=2,direct=1)
        shutdown()
        guest(cpu=2,boot=3,rom='RISCOS700.ROM',direct=1)
        shutdown()
        guest(cpu=3,rom='RISCOS256.ROM',direct=1)
        shutdown()
        guest(floppy=1,auto=1)
        shutdown()
        guest()
        shutdown()
        print('PASS: RPCD write4 preset and SD, all CPUs, MDF exclusion, temporary reset and legacy isolation')

        cmd[:]=[RPCM,0xc000,253,0]
        wait_for(lambda: struct.unpack_from('<I',ddr,12)[0]==RPCM)
        status(0)
        for direct,midi in [(1,1),(1,0),(0,1),(0,0)]:
            guest(boot=4,data=5,sd_boot=boot,sd_data=data,direct=direct,midi=midi)
            shutdown('SD87.log')
        print('PASS: RPCM MIDI on/off independent of persistent and temporary writes, no stale enable')

    worker=threading.Thread(target=beat)
    worker.start()
    try:
        # The attach command must never become a loader, even if the core
        # changes while the watcher hands it off. No local RBF is present.
        attach().wait(timeout=1)
        no_load()
        core.write_text('RiscPC')
        # A v76 beacon can advertise every display capability. Only the
        # profile ID distinguishes it from the new disk selector ABI.
        cmd[:2]=[OLD,0xc080]
        wait_for(lambda: struct.unpack_from('<I',ddr,12)[0]==OLD)
        p=attach()
        time.sleep(.16)
        assert not reply()
        core.write_text('MENU')
        p.wait(timeout=1)
        assert not reply()
        no_load()
        core.write_text('RiscPC')
        cmd[:2]=[NEW,0xc080]
        p=attach()
        status(0)
        assert p.poll() is None
        attach().wait(timeout=1)
        assert p.poll() is None
        # Going straight back to the menu must exit the supervisor.
        core.write_text('MENU')
        p.wait(timeout=1)
        assert menu_unlocked(tmp)
        no_load()
        print('PASS: attach82 requires a live v82 beacon, exits on menu and never sends load_core')

        core.write_text('RiscPC')
        p=attach()
        status(0)
        press()
        status(1)    # missing ROM
        (media/'RISCOS.ROM').write_bytes(b'Not a ROM')
        (media/'HD4.hdf').write_bytes(b'Legacy')
        press()
        status(2)    # missing HD4-46 must not fall back to HD4
        (media/'HD4-46.hdf').write_bytes(b'Normal')
        press(boot=1)
        status(2)    # missing optional Plus
        press(data=2)
        status(3)    # missing optional Pouet. Request has wrapped.
        (media/'Pouet.hdf').write_bytes(b'Data')
        status(3)    # adding the file cannot replay the previous edge
        press(cpu=3)
        status(1)
        assert log.read_text()=='Previous session\n'
        (media/'Bench81/HD4-Plus.hdf').write_bytes(b'Plus')
        (media/'Editors.hdf').write_bytes(bytes(3542)+b'Editors   ')
        for leaf in ('HD5.hdf','Demos.hdf','RISCOS256.ROM','RISCOS700.ROM'):
            (media/leaf).write_bytes(b'Optional')
        print('PASS: missing ROM, explicit boot and data selections, sequence wrap and no fallback')

        guest()
        press(cpu=1,boot=3)  # a second Start edge during the guest is ignored
        shutdown((RMA+'.log'))
        normal=(live/(RMA+'.log')).read_bytes()
        guest(profile=True)
        shutdown((PROFILE+'.log'))
        profile_saved=(live/(PROFILE+'.log')).read_bytes()
        guest(data=3)
        shutdown('Arcade87.log')
        guest(data=3,profile=True)
        shutdown('ArcadeP87.log')
        assert (live/(PROFILE+'.log')).read_bytes()==profile_saved
        guest(boot=1,data=2)
        shutdown('Games87.log')
        assert (live/(RMA+'.log')).read_bytes()==normal
        guest(cpu=1,boot=0,data=1)
        shutdown()
        guest(cpu=2,boot=3,data=3,rom='RISCOS700.ROM')
        shutdown()
        guest(cpu=3,rom='RISCOS256.ROM')
        shutdown()
        guest(boot=2)
        shutdown()
        assert not list(media.rglob('Work.hdf'))
        print('PASS: all CPU/disk slots, temporary overlay, diagnostic reset, independent snapshots')

        (tmp/'guest-fail').touch()
        press()
        status(4)
        (tmp/'guest-fail').unlink()
        guest()
        core.write_text('MENU')
        p.wait(timeout=2)
        assert menu_unlocked(tmp) and 'Disk flushed' in log.read_text()
        no_load()
        core.write_text('RiscPC')
        p=attach()
        status(0)
        guest()
        command('stop')
        p.wait(timeout=2)
        assert menu_unlocked(tmp) and 'Disk flushed' in log.read_text()
        no_load()
        print('PASS: retry, change of core during guest, foreground --menu-stop and lock release')

        # A detached watcher owns its own FIFO. Running it twice must not
        # create two supervisors. Stopping a session on the same core must
        # leave it stopped until a subsequent core transition.
        core.write_text('MENU')
        try:
            command('watch82')
            command('watch82')
            time.sleep(.31)
            assert menu_unlocked(tmp)
            core.write_text('RiscPC')
            status(0)
            guest()
            command('stop')
            assert menu_unlocked(tmp) and 'Disk flushed' in log.read_text()
            previous=log.read_bytes()
            time.sleep(.66)
            assert menu_unlocked(tmp) and log.read_bytes()==previous
            no_load()
            core.write_text('MENU')
            time.sleep(.45)
            core.write_text('RiscPC')
            status(0)
            guest(boot=1)
            core.write_text('MENU')
            wait_for(lambda: menu_unlocked(tmp))
            assert 'Disk flushed' in log.read_text()
            no_load()
        finally:
            core.write_text('MENU')
            command('unwatch82')
        core.write_text('RiscPC')
        time.sleep(.55)
        assert menu_unlocked(tmp)
        no_load()
        print('PASS: background watch, duplicate enable, stop without relaunch, next entry and disable')

        cmd[:]=[RPCH,0xc080,254,0]
        wait_for(lambda: struct.unpack_from('<I',ddr,12)[0]==RPCH)
        p=attach()
        status(0)
        saved={path:path.read_bytes() for path in live.glob('*87.log')}
        hdf_slots()
        for path,content in saved.items():
            assert path.read_bytes()==content,path.name
        floppy_slots()
        core.write_text('MENU')
        p.wait(timeout=2)
        assert menu_unlocked(tmp)
        no_load()
        print('PASS: RPCH selections preserve previous desktop, profile, arcade and games logs')
    finally:
        core.write_text('MENU')
        done.set()
        worker.join()
        for p in launches:
            if p.poll() is None:
                p.terminate()
                p.wait(timeout=2)
        os.close(fd)
        ddr.close()


if __name__=='__main__':
    with tempfile.TemporaryDirectory() as work:
        exercise(Path(work).resolve())
