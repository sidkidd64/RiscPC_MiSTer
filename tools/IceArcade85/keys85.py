#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Keyboard test of the actual !RunImage extracted from either IceArcade disc.

  sudo apt-get install brandy xvfb xauth xdotool imagemagick
  xvfb-run -a python3 keys85.py /tmp/hd85-out/HD5.hdf /tmp/ice-screens

Run in a dedicated virtual display. XTEST routes key events to the window
with keyboard focus. Screenshots are taken from the Brandy window itself.
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile
import time

import build85

def call(*args,body=None):
    return subprocess.run(args,capture_output=True,check=True,input=body,timeout=8).stdout

def xdo(*args):
    return call('xdotool',*args).decode().strip()

def choose_window():
    # SDL 1.2 need not expose _NET_WM_PID. On a private Xvfb display look
    # for the game window by geometry, accommodating scaling and re-creation.
    windows=[]
    for win in xdo('search','--onlyvisible','--name','').split():
        try:
            geom=dict(line.split('=',1) for line in xdo('getwindowgeometry','--shell',win).splitlines())
            w,h=int(geom['WIDTH']),int(geom['HEIGHT'])
            if w>=640 and h>=480 and w*3==h*4:
                windows.append((w*h,win))
        except subprocess.CalledProcessError:
            pass
    if not windows:
        raise RuntimeError('No matching SDL window')
    return min(windows)[1]

def pixels(png):
    # Native window size is preserved in the saved PNGs. Only the local
    # state probes use this normalized array.
    raw=call('convert','png:-','-alpha','off','-sample','640x480!','-depth','8','rgb:-',body=png)
    if len(raw)!=640*480*3:
        raise ValueError('unexpected image format')
    def at(x,y):
        i=3*(y*640+x)
        return raw[i:i+3]
    return at

def matches(state,at):
    bg=at(2,2)
    def lit(x,y):
        return at(x,y)!=bg
    def text(x,y,width):
        return any(lit(i,j) for i in range(x,x+width,2) for j in range(y,y+8))
    def marks(*points):
        return all(lit(x,y) for x,y in points)
    if state=='menu':
        return marks((81,231),(81,279),(81,325),(81,391),(520,225)) and not lit(75,225)
    if state=='skyrun':
        return marks((100,245),(540,245),(320,383),(45,334),(577,334))
    if state=='flight':
        return marks((100,245),(540,245),(496,383)) and not lit(320,383)
    if state=='pause':
        return marks((100,245),(540,245),(496,383)) and not lit(320,383) and text(184,432,40)
    if state in ('puls','puls2'):
        second=at(194,250)!=at(182,250)
        return (marks((36,98),(102,98),(169,98),(37,164),(103,166),(35,362))
                and not lit(96,135) and second==(state=='puls2'))
    if state=='drift':
        return marks((33,118),(34,125),(64,121),(420,119),(268,350),(140,324)) and not lit(520,225)
    if state=='lab':
        # The benchmark's last label is drawn after all 2400 rectangles.
        return (sum(lit(x,y) for x in range(50,591,15) for y in range(195,350,13))>200
                and text(456,168,12) and not text(480,168,28))
    raise ValueError(state)

def exercise(work,output,escape=''):
    with subprocess.Popen(['brandy','-quit','game.bas'],cwd=work,
                          env={**os.environ,'SDL_VIDEODRIVER':'x11','SDL_AUDIODRIVER':'dummy'}) as process:
        def key(name):
            window=choose_window()
            xdo('windowfocus','--sync',window)
            xdo('key','--delay','80',name)
            time.sleep(.10)
        def expect(state,filename=None):
            deadline=time.monotonic()+14
            last=None
            error=None
            while time.monotonic()<deadline and process.poll() is None:
                time.sleep(.12)
                try:
                    win=choose_window()
                    last=call('import','-window',win,'png:-')
                    if matches(state,pixels(last)):
                        if filename:
                            # Allow the interpreter to finish drawing labels.
                            time.sleep(.25)
                            snap=call('import','-window',win,'png:-')
                            if not matches(state,pixels(snap)):
                                continue
                            (output/(filename+'.png')).write_bytes(snap)
                        print('PASS: observed',state,flush=True)
                        return
                except (subprocess.CalledProcessError,RuntimeError) as err:
                    error=err
            if last:
                (output/('failed-'+state+'.png')).write_bytes(last)
            if error:
                print('Last X11 error',error,getattr(error,'stderr',None),flush=True)
            raise AssertionError(f'expected {state}, process status {process.poll()}')
        try:
            expect('menu',None if escape else '01-Menue')
            if escape:
                if escape!='menu':
                    key({'skyrun':'1','puls':'2','drift':'3','lab':'4'}[escape])
                    expect(escape)
                if escape=='skyrun':
                    key('space')
                    key('5')
                    expect('flight')
                key('Escape')
            else:
                key('1')
                expect('skyrun')
                key('space')
                key('5')
                expect('flight','02-Skyrun')
                key('p')
                expect('pause')
                key('space')
                key('q')
                expect('menu')
                key('2')
                expect('puls')
                key('space')
                expect('puls2','03-Puls')
                key('q')
                expect('menu')
                key('3')
                expect('drift','04-Drift')
                key('q')
                expect('menu')
                key('4')
                expect('lab','05-Labor')
                key('space')
                expect('menu')
                key('q')
            if process.wait(timeout=6)!=0:
                raise RuntimeError('Brandy exit status '+str(process.returncode))
            print('PASS: exited via', 'Escape from '+escape if escape else 'Q from menu',flush=True)
        finally:
            if process.poll() is None:
                process.kill()
                process.wait()

def main(image,output):
    output.mkdir(exist_ok=True,parents=True)
    lo,ex,attr,raw=build85.adfs.verify(image)['!IceArcade/!RunImage']
    if (lo,ex,attr)!=build85.adfs.file_info(0xffb) or raw!=build85.contents()['!IceArcade/!RunImage'][0]:
        raise ValueError('wrong filetype or unexpected program')
    print('Testing unchanged !RunImage from',image,flush=True)
    with tempfile.TemporaryDirectory() as work:
        (Path(work)/'game.bas').write_bytes(raw)
        exercise(work,output)
        for state in ('menu','skyrun','puls','drift','lab'):
            exercise(work,output,state)

if __name__=='__main__':
    args=argparse.ArgumentParser(description=__doc__)
    args.add_argument('image',type=Path)
    args.add_argument('output',type=Path)
    opts=args.parse_args()
    main(opts.image,opts.output)
