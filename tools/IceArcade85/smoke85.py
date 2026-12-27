#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Cross-check every puzzle and exercise tokenized games with Brandy.

  python3 smoke85.py --static
  SDL_AUDIODRIVER=dummy xvfb-run -a python3 smoke85.py
"""
from collections import deque
from pathlib import Path
import argparse
import os
import shutil
import subprocess
import tempfile
import build85 as game

DIR={'W':(0,-1),'A':(-1,0),'S':(0,1),'D':(1,0)}

def flight(m,state,key):
    (x,y),stars=state
    dx,dy=DIR[key]
    while m[y+dy][x+dx]!='#':
        x+=dx
        y+=dy
        if m[y][x]=='*':
            stars=stars-{(x,y)}
        if m[y][x]=='X' and not stars:
            break
    return (x,y),stars

def shortest(i):
    m=game.world(i)
    cells=[(x,y) for y,row in enumerate(m) for x,v in enumerate(row)]
    initial,=[(x,y) for (x,y) in cells if m[y][x]=='@']
    goal,=[(x,y) for (x,y) in cells if m[y][x]=='X']
    stars=frozenset((x,y) for x,y in cells if m[y][x]=='*')
    assert len(stars)==3
    q=deque([('',(initial,stars))])
    seen={(initial,stars)}
    while q:
        path,state=q.popleft()
        if state==(goal,set()):
            return path
        for k in DIR:
            new=flight(m,state,k)
            if new not in seen:
                seen.add(new)
                q.append((path+k,new))
    raise AssertionError('no solution '+str(i))

def static():
    items=game.contents()
    assert items['!IceArcade/!RunImage'][1]==0xffb
    assert items['!IceArcade/!Run'][1]==0xfeb
    for level,definition in enumerate(game.PULSE):
        cells=[1]*25
        hints=[ord(k)-65 for k in definition]
        assert sorted(set(hints))==hints and min(hints)>=0 and max(hints)<25
        def press(i):
            for j in range(25):
                if abs(j%5-i%5)+abs(j//5-i//5)<=1:
                    cells[j]^=1
        for i in hints:
            press(i)
        for i in hints:
            assert sum(cells)<25
            press(i)
        assert sum(cells)==25
        assert game.LEVELS[level][0]==shortest(level)
    seed=1
    answer=0
    for i in range(60000):
        seed=(109*seed+89)&65535
        answer^=seed
    assert answer==2112
    print('PASS: 8 switch boards, 8 shortest glide solutions, 60000 steps, BASIC line round trip')

def drive():
    # Keep the application and all game loops intact, replace only keyboard
    # input, install a reporting handler and fast-forward the waiting loops.
    steps=[]
    def keys(stage,s):
        steps.extend((stage,ch) for ch in s)
    keys(0,'1')
    keys(1,'q')
    keys(0,'1')
    keys(1,' 15PADADPx'+'.'*12+'Q')
    keys(0,'1')
    keys(1,' '+'.'*55+'Q')
    # Fly one full course at every speed. Predict collision frames
    # independently, then consult the actual generated lane just before
    # steering. No need to seed or replace the interpreter's RND.
    keys(0,'1')
    keys(1,' ')
    heights=[284,189,94]
    crossed=0
    frames=0
    while crossed<45:
        heights=[y+5+crossed//9 for y in heights]
        hits=[i for i,y in enumerate(heights) if y>=344]
        assert len(hits)<=1
        if hits:
            i=hits[0]
            keys(1,chr(60+i))
            heights[i]=102
            crossed+=1
        else:
            keys(1,'.')
        frames+=1
    assert frames==550
    keys(5,'v')
    keys(0,'2')
    keys(2,'WsADr')
    for board in game.PULSE:
        keys(2,'H '*len(board))
    keys(5,'X')
    keys(0,'3')
    keys(3,'hR')
    for road,_ in game.LEVELS:
        keys(3,road)
    keys(5,'X')
    keys(0,'4')
    keys(4,'Q')
    keys(0,'Q')
    chunks=[''.join(str(a)+b for a,b in steps[i:i+48]) for i in range(0,len(steps),48)]
    script=['ON ERROR zf%=OPENOUT("failed"):BPUT#zf%,ERR:BPUT#zf%,ERL DIV 256:BPUT#zf%,ERL MOD 256:BPUT#zf%,step% DIV 256:BPUT#zf%,step% MOD 256:CLOSE#zf%:END',
            f'DIM inputs$({len(chunks)-1})']
    script.extend(f'inputs$({i})="{chunk}"' for i,chunk in enumerate(chunks))
    script.extend(('step%=0','checked%=0','expected%=0'))
    found=[]
    entries={'DEF PROCmenu':0,'DEF PROCsky':1,'DEF PROCpulse':2,
             'DEF PROCdrift':3,'DEF PROCbench':4,'DEF PROCfinish(t$,s$,ink%)':5}
    for line in game.source():
        if line.startswith('ON ERROR '):
            continue
        if line in entries:
            script.append(line)
            script.append('stage%='+str(entries[line]))
            found.append(entries[line])
        elif line.startswith('IF wait%<0 THEN ch%=GET'):
            script.extend(('letter$=MID$(inputs$(step% DIV 48),1+2*(step% MOD 48),2)',
                           'IF ASC(letter$)-48<>stage% THEN ERROR 100,"wrong stage"',
                           'ch%=ASC(MID$(letter$,2,1))','step%=step%+1',
                           'IF ch%>=60 AND ch%<=62 THEN expected%=expected%+1+4*kind%(ch%-60):ch%=49+((track%(ch%-60)+1-kind%(ch%-60)) MOD 5)',
                           'IF ch%=118 THEN IF t$<>"ZIEL" OR lives%<>3 OR passed%<>45 OR score%<>expected% OR record%<>score% THEN ERROR 102,"bad flight"'))
        elif line.startswith('UNTIL wait%>=5') or line.startswith('UNTIL TIME-t%>=3'):
            script.append('UNTIL 1')
        elif line.startswith('IF test%=2112 THEN'):
            script.extend((line,'checked%=test%'))
        elif line=='END':
            script.extend((f'IF step%<>{len(steps)} OR checked%<>2112 THEN ERROR 101,"incomplete"',
                           'zf%=OPENOUT("passed")','BPUT#zf%,85','CLOSE#zf%','END'))
        else:
            script.append(line)
    assert sorted(found)==list(range(6))
    return script

def brandy():
    exe=shutil.which('brandy')
    if not exe:
        raise RuntimeError('brandy is required for the emulator test')
    test=drive()
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        for tag,raw in [('text',''.join(f'{i*10}{s}\n' for i,s in enumerate(test,1)).encode('ascii')),
                        ('token',game.tokenize(test))]:
            work=root/tag
            work.mkdir()
            (work/'test.bas').write_bytes(raw)
            try:
                r=subprocess.run([exe,'-quit','test.bas'],cwd=work,timeout=75,
                                 capture_output=True,env={**os.environ,'SDL_AUDIODRIVER':'dummy'})
            except subprocess.TimeoutExpired as e:
                print(e.stdout,e.stderr,flush=True)
                raise
            if (work/'failed').is_file():
                err,hi,lo,a,b=(work/'failed').read_bytes()[:5]
                n=hi*256+lo
                print('error',err,'at',n,'input',a*256+b,flush=True)
                print([(k*10,test[k-1]) for k in range(max(n//10-2,1), min(n//10+3,len(test)+1))])
            if r.returncode or not (work/'passed').exists() or (work/'passed').read_bytes()!=b'U':
                print('Directory',list(work.iterdir()))
                print(r.stdout,r.stderr)
                raise RuntimeError(f'Brandy {tag} failed (exit {r.returncode})')
            print('PASS: Brandy',tag,'menu, pause, controls, all 45 flight targets, 16 boards, benchmark, return')

if __name__=='__main__':
    args=argparse.ArgumentParser(description=__doc__)
    args.add_argument('--static',action='store_true')
    static()
    if not args.parse_args().static:
        brandy()
