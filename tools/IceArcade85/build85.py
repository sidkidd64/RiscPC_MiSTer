#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build original !IceArcade as a RISC OS data disc and a Spark-compatible ZIP.

Run from anywhere. Uses the project's adfs.py, also supports a copy next to
this script for the stand-alone source distribution. No network or guest
ROM is needed. The image is never overwritten.
"""
from pathlib import Path
import argparse
import hashlib
import re
import struct
import sys
import zipfile

HERE = Path(__file__).resolve().parent
for d in (HERE, HERE.parent.parent / 'firmware'):
    if (d / 'adfs.py').is_file():
        sys.path.insert(0, str(d))
        break
import adfs

# The game uses a small common subset of BBC BASIC II and V. Do not silently
# emit an unknown token. The code contains no numeric line references.
TOKEN = {
    'AND':0x80, 'DIV':0x81, 'EOR':0x82, 'MOD':0x83, 'OR':0x84,
    'ERROR':0x85, 'STEP':0x88, 'TAB(':0x8a, 'ELSE':0x8b, 'THEN':0x8c,
    'TIME':0x91, 'ASC':0x97, 'ERL':0x9e, 'ERR':0x9f, 'FN':0xa4,
    'GET':0xa5, 'INKEY':0xa6, 'LEN':0xa9, 'RND':0xb3, 'TO':0xb8,
    'MID$(' :0xc1, 'STR$':0xc3, 'BPUT':0xd5, 'CLOSE':0xd9, 'CLS':0xdb,
    'DEF':0xdd, 'DIM':0xde, 'END':0xe0, 'ENDPROC':0xe1, 'FOR':0xe3,
    'GCOL':0xe6, 'IF':0xe7, 'LOCAL':0xea, 'MODE':0xeb, 'MOVE':0xec,
    'NEXT':0xed, 'ON':0xee, 'VDU':0xef, 'PLOT':0xf0, 'PRINT':0xf1,
    'PROC':0xf2, 'REM':0xf4, 'REPEAT':0xf5, 'REPORT':0xf6,
    'COLOUR':0xfb, 'UNTIL':0xfd, 'OPENOUT':0xae
}
BY_CODE = {v:k for k,v in TOKEN.items()}

# Each pixel row consumes five bits. The generator expands these glyphs
# into safe printable string constants for the portable BASIC program.
FONT = """
0E11111F111111 1E11111E11111E 0F10101010100F 1E11111111111E
1F10101E10101F 1F10101E101010 0F10101711110F 1111111F111111
1F04040404041F 0702020202120C 11121418141211 1010101010101F
111B1515111111 11191513111111 0E11111111110E 1E11111E101010
0E11111115120D 1E11111E141211 0F10100E01011E 1F040404040404
1111111111110E 11111111110A04 1111111515150A 11110A040A1111
11110A04040404 1F01020408101F
""".split()
PULSE = ('M','GIQS','ACEUWY','BFHMNOR','CGKOPRUV','ADEHKNQRVY','BCFHJLMOTX','ADEGHJMOQRTUWY')

# Every route has been checked by breadth-first search, including collection
# of intermediate objects during a glide. The outer wall is always solid.
LEVELS = [
    ('ADWA',('##.#.#####..#','#.##........#','#......#....#','#.....#.....#','#.#...#....##','#.X*........#','#..*..*@....#')),
    ('SDWDA',('#...##......#','#....**X*#..#','#...#.#.....#','#.#.#...##..#','#.#.........#','#.@.......###','##....#..#..#')),
    ('SAWDSAW',('###.@.......#','#*...X......#','#...........#','#...#.......#','#.##........#','#........##.#','###.#...**..#')),
    ('DASDWASAW',('#.......##..#','#..X##....#.#','#.#.#...@.*.#','#...#.....###','#...#*..*...#','#.#.........#','#....#......#')),
    ('AWDSASAWDSA',('#...........#','#.*.@...#...#','#.#.#*..X...#','#.*........##','#.#..##.....#','#.......#.#.#','###.#.#.....#')),
    ('DSAWAWSDWASDW',('#*.....###@.#','#......*....#','#......#....#','#.#.#.###...#','#...#..X.#.##','#....*#.....#','#.......#..##')),
    ('WDAWAWADSASDSDW',('#*..#...#...#','##.......#..#','#..###.#..*.#','#...#.......#','#....#.....##','#....*##..#X#','#.#......@..#')),
    ('AWASDWDASDWADSAWA',('#.....X....##','#...#.#..#.@#','#.#..*......#','#....###*#..#','##...*......#','#...........#','#......#....#')),
]
BORDER = '#' * 13

def world(i):
    return (BORDER,) + LEVELS[i][1] + (BORDER,)

def source():
    core = (HERE / 'Arcade.bas').read_text(encoding='ascii').splitlines()
    extra = ['DEF PROCassets']
    if len(FONT) != 26 or len(PULSE) != 8 or len(LEVELS) != 8:
        raise ValueError('incomplete assets')
    for i, pattern in enumerate(FONT):
        rows = bytes.fromhex(pattern)
        if len(rows) != 7 or max(rows)>31:
            raise ValueError('invalid glyph')
        glyph = ''.join(chr(65+n) for n in rows)
        extra.append(f'glyph$({i})="{glyph}"')
    for i,(path,_) in enumerate(LEVELS):
        extra.extend((f'pulse$({i})="{PULSE[i]}"', f'routes$({i})="{path}"'))
        for y,s in enumerate(world(i)):
            if len(s)!=13 or s[0]!='#' or s[-1]!='#':
                raise ValueError('invalid level')
            extra.append(f'maps$({i},{y})="{s}"')
    return [s.strip() for s in core+extra+['ENDPROC'] if s.strip()]

def tokenize_line(s):
    out = bytearray()
    while s:
        if s.startswith('"'):
            n = s.index('"',1)+1
            out.extend(s[:n].encode('ascii'))
        elif s[0].isupper():
            word = re.match('[A-Z]+[$]?',s)[0]
            if word+'(' in TOKEN and s.startswith(word+'('):
                word += '('
            n=len(word)
            if word not in TOKEN:
                raise ValueError('unknown keyword '+word+' in '+s)
            out.append(TOKEN[word])
            if word=='REM':
                out.extend(s[n:].encode('ascii'))
                break
        else:
            n=1
            out.append(ord(s[0]))
        s=s[n:]
    return bytes(out)

def tokenize(lines):
    out=bytearray()
    for no,s in enumerate(lines,1):
        content=tokenize_line(s)
        if len(content)>251:
            raise ValueError(f'line too long {no*10}: {s}')
        out.extend(struct.pack('>BHB',13,10*no,len(content)+4))
        out.extend(content)
    return bytes(out)+b'\r\xff'

def detokenize(data):
    lines=[]
    p=0
    while data[p:]!=b'\r\xff':
        cr,no,n=struct.unpack_from('>BHB',data,p)
        if cr!=13 or no!=10*(len(lines)+1) or n<5:
            raise ValueError('invalid BASIC line header')
        s=''.join(BY_CODE[b] if b>=128 else chr(b) for b in data[p+4:p+n])
        lines.append(s)
        p+=n
    return lines

def contents():
    lines=source()
    game=tokenize(lines)
    if detokenize(game)!=lines:
        raise ValueError('token round trip failed')
    listing=''.join(f'{i*10}{s}\n' for i,s in enumerate(lines,1)).encode('ascii')
    manual=(HERE/'LiesMich').read_bytes()
    manual.decode('ascii')
    return {
        '!IceArcade/!Run': (b'WimpSlot -min 256k\nBASIC -quit <Obey$Dir>.!RunImage\n',0xfeb),
        '!IceArcade/!RunImage':(game,0xffb),
        '!IceArcade/!Help':(manual,0xfff),
        'LiesMich':(manual,0xfff),
        'Source/Arcade':(listing,0xfff),
    }

def populate(disc):
    for name,(body,kind) in contents().items():
        disc.add_file(name,body,kind)
    return disc

def export_spark(target):
    with zipfile.ZipFile(target,'x') as out:
        for name,(body,kind) in contents().items():
            file=zipfile.ZipInfo(name,(2026,12,27,0,0,0))
            file.extra=struct.pack('<HH4sIIII',0x4341,20,b'ARC0',*adfs.file_info(kind),0)
            out.writestr(file,body,compress_type=zipfile.ZIP_DEFLATED)

def main(path):
    path.mkdir(parents=True,exist_ok=True)
    file=path/'HD5.hdf'
    boot=path/'HD4.hdf'
    arc=path/'IceArcade85.zip'
    entries=populate(adfs.Image('IceArcade',data_only=True)).write(file)
    other=populate(adfs.Image('IceBoot')).write(boot)
    if other['!Boot']!=(*adfs.file_info(0xfeb),b'Desktop\n') or boot.stat().st_size!=128*1024*1024:
        raise ValueError('invalid boot disc')
    export_spark(arc)
    copy=adfs.Image('IceArcade',data_only=True)
    copy.add_zip(arc)
    for name,(raw,typ) in contents().items():
        item=copy.root
        for leaf in name.split('/'):
            item=item.children[adfs.encoded(leaf).upper()]
        if item.data!=raw or item.meta!=adfs.file_info(typ):
            raise ValueError('archive mismatch '+name)
        if entries[name]!=(*adfs.file_info(typ),raw) or entries[name]!=other[name]:
            raise ValueError('disc mismatch '+name)
    if '!Boot' in entries or file.stat().st_size!=128*1024*1024:
        raise ValueError('unexpected boot file or geometry')
    print(f'PASS: 128 MiB FileCore data disc, {len(entries)} objects, SparkFS round trip')
    print('PASS: 128 MiB FileCore boot disc, Desktop Obey, same application')
    for p in (file,boot,arc):
        with p.open('rb') as f:
            h=hashlib.sha256()
            for chunk in iter(lambda: f.read(1024*1024),b''):
                h.update(chunk)
            print(h.hexdigest(),p.name)

if __name__=='__main__':
    args=argparse.ArgumentParser(description=__doc__)
    args.add_argument('destination',type=Path)
    main(args.parse_args().destination)
