# SPDX-License-Identifier: GPL-2.0-only
"""Cross-check the VIDC20 monitor file against the raster tests."""
from pathlib import Path
import re,sys
fw=Path(sys.argv[1])
m=(fw/'IceModes.mdf').read_bytes().decode('ascii')
assert '\r' not in m
records=m.split('startmode\n')
head=records.pop(0)
assert head.startswith('file_format:1\nmonitor_title:IceModes\nDPMS_state:0\n')
assert all(s.startswith('#') for s in head.splitlines()[3:])
rasters=[]
for s in records:
    lines=s.splitlines()
    assert len(lines)==8 and lines[-1]=='endmode'
    parts=dict(line.split(':',1) for line in lines[:-1])
    assert list(parts)==['mode_name','x_res','y_res','pixel_rate','h_timings','v_timings','sync_pol']
    w,h=int(parts['x_res']),int(parts['y_res'])
    assert parts['mode_name']==f'{w} x {h}' and len(parts['mode_name'])<=19
    ht,vt=([int(i) for i in parts[k].split(',')] for k in ['h_timings','v_timings'])
    assert len(ht)==len(vt)==6 and ht[3]==w and vt[3]==h
    assert min(ht+vt)>=0 and not any(i%2 for i in ht) and not sum(ht)%4
    assert 0<=int(parts['sync_pol'])<4
    rate=int(parts['pixel_rate'])
    hz=rate*1000/sum(ht)/sum(vt)
    assert 49<hz<70 and 8000<=rate<=150000
    rasters.append((w,h))
    print('%4d x %4d   %6d kHz   %6.2f Hz' % (w,h,rate,hz))
c=(fw/'test_modes87.c').read_text().split('static const unsigned modes[][2]={')[1].split('};')[0]
assert rasters==[(int(w),int(h)) for w,h in re.findall(r'\{(\d+),(\d+)\}',c)]
assert len(set(rasters))==40 and (320,200) in rasters
assert sum(w*h*d<=2*1024*1024*8 for w,h in rasters for d in [1,2,4,8,16,32])==230
sys.path.insert(0,str(fw))
import icemodes87
items={k:(typ,body) for k,typ,body in icemodes87.files(m.encode())}
assert items[b'Doom320']==(0xfeb,b'LoadModeFile <Obey$Dir>.IceModes\nWimpMode X320 Y200 C256\n')
assert items[b'Modes']==(0xfeb,b'LoadModeFile <Obey$Dir>.IceModes\nWimpMode X800 Y600 C256\n')
print('PASS: 40 mode file timings, 230 VRAM raster cases, both mode commands')
