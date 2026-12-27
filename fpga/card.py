#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the RiscPC test card as a tiled FPGA ROM with the Icebird emblem."""
from pathlib import Path
from math import isqrt

palette = ('081226', '0e2040', '142f59', '1d4678', '245ea0', '2284c6',
           '1cafe3', '43e8ff', '96f3ff', 'd4faff', 'ffffff', '07853b',
           '0dbf39', 'ff9c46', 'ffda83', '75ed20')
W, H = 320, 240
pixels = [bytearray(W) for _ in range(H)]


def box(x, y, w, h, c):
    assert 0 <= x <= x+w <= W and 0 <= y <= y+h <= H
    for row in pixels[y:y+h]:
        row[x:x+w] = bytes([c])*w


def poly(c, *vertices):
    # Scan convert at pixel centres using an even-odd fill.
    for y in range(min(v[1] for v in vertices), max(v[1] for v in vertices)):
        crossings = []
        for (x0,y0),(x1,y1) in zip(vertices, vertices[1:]+vertices[:1]):
            if (y0 <= y < y1) or (y1 <= y < y0):
                crossings.append(round(x0+(y+0.5-y0)*(x1-x0)/(y1-y0)))
        crossings.sort()
        for a,b in zip(crossings[::2], crossings[1::2]):
            box(a,y,b-a,1,c)


# Status text uses seven rows, five bits per row.
font = {
    'W':'1111111515150a', 'N':'11191915131311', '+':'0004041f040400',
    'K':'11121418141211',
    'i':'04000404040404', 's':'00000f100e011e', 'c':'00000f1010100f',
    'm':'00001a15151515', 'e':'00000e111f100e', 'r':'00001619101010',
    'A':'0e11111f111111', 'B':'1e11111e11111e', 'C':'0f10101010100f',
    'D':'1e11111111111e', 'E':'1f10101e10101f', 'F':'1f10101e101010',
    'G':'0f10101311110f', 'H':'1111111f111111', 'I':'1f04040404041f',
    'M':'111b1515111111', 'O':'0e11111111110e', 'P':'1e11111e101010',
    'R':'1e11111e141211', 'S':'0f10100e01011e', 'T':'1f040404040404',
    'V':'11111111110a04', 'X':'11110a040a1111', 'Z':'1f01020408101f',
    '0':'0e11131519110e', '1':'040c040404040e', '2':'1e01010e10101f',
    '3':'1e01010e01011e', '4':'02060a121f0202', '5':'1f10101e01011e',
    '6':'0e10101e11110e', '7':'1f010204080808', '8':'0e11110e11110e',
    '/':'01010204081010', '.':'00000000000004', ' ':'00000000000000'
}


def text(x, y, label, c):
    for ch in label:
        for i,bits in enumerate(bytes.fromhex(font[ch])):
            for j in range(5):
                if bits & (16 >> j):
                    box(x+j, y+i, 1, 1, c)
        x += 6


# Proportional pixel font for the narrow spaces either side of the water.
# One digit per row (two for 5-bit glyphs). The last row is for descenders.
credit_font = {
    ' ': (2, '00000000'), ':': (1, '00100100'), '&': (5, '0c12140815120d00'),
    'A': (3, '25575550'), 'C': (3, '34444430'), 'D': (3, '65555560'),
    'I': (3, '72222270'), 'K': (4, '99aca990'), 'L': (3, '44444470'),
    'S': (3, '34421160'), '4': (3, '15557110'), '6': (3, '34465520'),
    'b': (3, '44655560'), 'c': (3, '00344430'), 'd': (3, '11355530'),
    'e': (3, '00257430'), 'g': (3, '00355316'), 'i': (1, '10111110'),
    'k': (3, '44566550'), 'm': (5, '00001a1515151500'), 'o': (3, '00255520'),
    'r': (3, '00564440'), 'y': (3, '00555316'), 'z': (3, '00712470')
}


def credit(label, names, right=False):
    line = label + ' ' + names
    width = sum(credit_font[ch][0]+1 for ch in line)-1
    x = W-16-width if right else 16
    for pos,ch in enumerate(line):
        w, data = credit_font[ch]
        rows = bytes.fromhex(data) if w > 4 else [int(v,16) for v in data]
        assert len(rows) == 8 and max(rows) < (1 << w)
        for y,bits in enumerate(rows,128):
            for j in range(w):
                if bits & (1 << (w-j-1)):
                    assert pixels[y][x+j] == 0
                    pixels[y][x+j] = 7 if pos < len(label) else 9
        x += w+1


def landscape():
    # Arctic sky, polar sun and a band of reflected light on the water.
    for y in range(27,135):
        c = 1 if y < 51 else 2 if y < 77 else 3 if y < 98 else 4 if y < 111 else 2
        box(16,y,288,1,c)
    for i in range(74):
        x,y = 20+(i*113)%279, 32+(i*79)%57
        box(x,y,1,1, 5 if i%4 else 8)
    for x,y in [(60,57),(256,49),(212,38),(33,74),(236,72)]:
        box(x-2,y,5,1,6)
        box(x,y-2,1,5,6)
        pixels[y][x] = 10
    for dy in range(-43,44):
        d = isqrt(43*43-dy*dy)
        if dy < 19 or dy % 4:
            box(160-d, 78+dy, 2*d+1, 1, 7 if dy < -20 else 6 if dy < 0 else 5)
    for x,y,w in [(28,84,54),(61,79,31),(216,81,69),(251,76,45),(34,89,20)]:
        box(x,y,w,1,5)
    for x,y,w in [(16,79,67),(45,93,67),(72,88,69),(188,87,68),(237,70,67)]:
        m = x + w//2
        poly(4,(x,111),(m,y),(x+w,111))
        poly(2,(m,y),(x+w,111),(m+5,111))
        poly(8,(m,y),(m+11,y+10),(m+2,y+5),(m-2,y+10),(m-4,y+7),(m-15,y+14))
    for i in range(45):
        x,y = 28+(i*61)%226, 112+(i*29)%21
        box(x,y,3+i%19,1,3+i%3)
    for y in range(112,134,2):
        w = (135-y)*3
        box(160-w//2+y%5,y,w,1,5+(y%3))
    poly(0,(16,83),(43,101),(48,99),(71,115),(94,119),(117,135),(16,135))
    poly(0,(304,78),(281,99),(273,97),(249,113),(235,112),(190,135),(304,135))


def bird():
    # Pixel data supplied by the Icebird site owner. Left emblem only,
    # x=2..167, y=0..106 in the 600x108 header. Entry zero is the
    # original flat background. Keep the shadow and all foreground RGBs.
    global palette
    header, *rows = Path(__file__).with_name('icebird.hex').read_text().splitlines()
    colours = header.split()
    assert colours[0] == '002830' and len(rows) == 107
    offset = len(palette)-1
    palette += tuple(colours[1:])
    for y, row in enumerate(rows, 28):
        codes = bytes.fromhex(row)
        assert len(codes) == 166 and max(codes) < len(colours)
        for x, code in enumerate(codes, 77):
            if code:
                pixels[y][x] = offset + code


def badge(x, y):
    # RiscPC case badge, redrawn on a 162 x 36 grid. The lettering
    # is reversed out of navy for the card. No host font or image library.
    # Reference: chrisacorns.computinghistory.org.uk/Pics/RPC75B2.jpg
    def shape(c, *p):
        poly(c, *((x+a,y+b) for a,b in p))

    # Acorn. The stem slopes right below the cup. Keep a one-pixel
    # gap between cup and nut when doubled for the VGA raster.
    dark, green, bright = 11, 12, 15
    shape(dark, (13,0),(18,3),(22,7),(25,13),(26,16),(26,22),(0,22),
          (0,16),(2,10),(5,6),(9,2))
    shape(green, (13,0),(18,3),(21,7),(23,11),(24,17),(24,21),(0,21),
          (0,16),(2,10),(5,6),(9,2))
    shape(bright, (13,0),(17,5),(19,10),(20,17),(19,21),(4,21),
          (4,13),(6,7),(9,3))
    shape(green, (13,0),(17,4),(20,9),(22,15),(22,21),(20,21),(19,12),(17,6))
    shape(10, (13,1),(17,6),(19,12),(20,19),(19,19),(18,12),(16,6))
    shape(dark, (0,23),(26,23),(24,27),(20,30),(15,31),(18,33),(21,33),
          (23,35),(22,36),(17,36),(13,34),(11,31),(6,30),(2,27))
    shape(green, (0,23),(22,23),(20,26),(16,29),(10,30),(5,29),(2,27))
    shape(bright, (3,23),(20,23),(18,26),(14,28),(9,28),(6,27))
    shape(10, (18,23),(20,23),(17,27),(15,27))

    # Bold Risc
    shape(10, (34,3),(48,3),(53,4),(56,7),(57,10),(57,14),(56,17),
          (54,19),(51,20),(59,33),(51,33),(44,21),(41,21),(41,33),(34,33))
    shape(0, (41,8),(47,8),(49,9),(50,11),(50,13),(49,15),(47,16),(41,16))
    box(x+61,y+3,7,6,10)
    box(x+61,y+11,7,22,10)
    shape(10, (90,12),(90,17),(85,15),(80,15),(78,16),(78,18),(87,21),
          (90,23),(91,25),(91,28),(89,31),(85,33),(78,33),(72,32),(72,27),
          (78,29),(83,29),(85,28),(85,26),(76,23),(73,21),(72,19),(72,16),
          (74,13),(78,11),(85,11))
    shape(10, (112,12),(112,17),(108,16),(105,16),(102,17),(100,20),
          (100,24),(102,27),(105,28),(108,28),(112,27),(112,32),(108,33),
          (103,33),(98,31),(95,28),(93,24),(93,20),(95,16),(98,13),(103,11),(108,11))

    # Light PC
    shape(10, (116,3),(127,3),(131,4),(134,7),(135,10),(135,13),
          (134,16),(131,19),(127,20),(118,20),(118,33),(116,33))
    shape(0, (118,5),(127,5),(130,6),(132,8),(133,10),(133,13),(132,15),
          (130,17),(127,18),(118,18))
    shape(10, (162,6),(162,9),(157,6),(153,5),(149,5),(145,7),(142,10),
          (140,15),(140,21),(142,26),(145,29),(149,31),(153,31),(157,30),
          (162,27),(162,30),(158,32),(153,33),(148,33),(144,31),(140,27),
          (138,23),(137,18),(138,13),(140,9),(144,5),(148,3),(153,3),(158,4))


# Original 54 x 21 pixel drawings of Acorn processor cards.
# Layout references from Chris's Acorns, Centre for Computing History
# https://chrisacorns.computinghistory.org.uk/32bit_FI.html#CPUs
# ARM610 (30 MHz), ARM710 and ART10 (233 MHz), front views.
def processor(mid, y, model, accent):
    def ink(rgb):
        global palette
        if rgb not in palette:
            palette += (rgb,)
        return palette.index(rgb)

    def rect(u,v,w,h,c):
        assert 0 <= u <= 54-w and 0 <= v <= 21-h
        box(mid-27+u, y+v, w, h, c)

    idx = ('ARM610', 'ARM710', 'StrongARM').index(model)
    trace, pcb, copper, rim = map(ink, (
        ('064341','077366','169279','5ce3a2'),
        ('065432','128044','35a75a','85df7c'),
        ('084332','10643f','24854d','75d384'))[idx])
    black, chip, bevel, steel, lead, paper, golden, gold, hi = map(ink,
        ('061224','192739','34465c','8297aa','c0d0d7','f1f5da','ac692b','e9a43c','ffda6d'))
    # Proud shoulders and a long recessed row of gold fingers.
    rect(0,1,54,15,trace)
    rect(1,0,52,16,pcb)
    rect(1,0,52,1,rim)
    rect(0,1,1,14,copper)
    rect(1,15,52,1,trace)
    rect(3,16,48,5,trace)
    for i in range(4,51,2):
        rect(i,16,1,5,gold)
        rect(i,16,1,1,golden)
        rect(i,17,1,2,hi)
    # Signal fan-out to the card edge.
    cx = (28,33,16)[idx]
    for j in range(5):
        d = 2+j
        for sign in (-1,1):
            x0=cx+sign*7
            x1=cx+sign*(7+d)
            rect(min(x0,x1),7+j,d+1,1,copper)
            for k in (1,2):
                rect(x1+sign*k,7+j+k,1,1,copper)
            rect(x1+sign*3,10+j,1,6-j,copper)
    for a in range(3):
        rect(24+2*a,13,1,3,copper)
    for edge in (2,50):
        rect(edge,2,2,2,trace)
        rect(edge,2,1,1,hi)

    def component(x,v,c=chip):
        rect(x,v,4,2,trace)
        rect(x,v,4,1,lead)
        rect(x+1,v,2,1,c)

    def oscillator(x,v,w,h):
        rect(x,v+1,w,h,trace)
        rect(x,v,w,h,steel)
        rect(x+1,v,w-2,h,lead)
        rect(x+1,v,w-2,1,paper)
        rect(x+2,v+2,w-4,1,steel)

    def ic(x,v):
        for k in range(0,7,2): rect(x,v+k,7,1,lead)
        rect(x+1,v,5,7,chip)
        rect(x+1,v,1,7,bevel)
        rect(x+2,v+1,1,1,lead)

    if idx == 0:
        oscillator(6,3,9,5)
        for u,v in [(3,11),(8,11),(15,6),(15,9),(38,4),(43,4),(45,12)]:
            component(u,v)
        rect(6,9,6,1,paper)
        rect(43,7,5,3,copper)
        for u in (43,45,47):rect(u,8,1,1,hi)
        rect(37,2,9,1,paper)
        rect(15,2,4,1,lead)
    elif idx == 1:
        oscillator(6,2,8,5)
        rect(4,9,14,5,paper)
        for u in (5,6,8,10,11,13,16):rect(u,10,1,3,bevel)
        component(17,2)
        component(17,5)
        component(43,6)
        component(44,11)
        rect(42,2,6,2,lead)
        rect(22,9,2,3,rim)
    else:
        oscillator(38,3,10,6)
        ic(28,2)
        for u,v in [(4,5),(3,12),(24,3),(24,7),(28,11),(34,11),(40,11),(46,11)]:
            component(u,v, gold if u in (34,24) else chip)
        rect(25,1,3,1,paper)
        rect(36,2,1,6,rim)

    # Package, fine-pitch leads, pin-one mark and silk-screen highlights.
    left=cx-6
    rect(left,3,13,12,trace)
    for j in range(1,12,2):
        rect(left+j,1,1,14,lead)
        rect(left-1,2+j,14,1,lead)
    rect(left,2,12,12,black)
    rect(left,2,12,1,bevel)
    rect(left,2,1,11,bevel)
    rect(left+1,3,10,10,chip)
    rect(left+2,4,1,1,paper)
    rect(left+3,7,6,1,steel)
    rect(left+3,9,4,1,bevel)
    if idx == 2:
        rect(left+2,6,8,3,bevel)
        for j in range(3,10,2):rect(left+j,7,1,1,lead)

    # Keep the original letter masks and colours, centred below each board.
    glyphs = {
        'A': '1c366363637f7f6363', 'R': '7c7e63637e7c6e6763',
        'M': '63777f7f6b63636363', '6': '1c3060607c6666663c',
        '7': '7e060c0c1818303030', '1': '18381818181818187e',
        '0': '3c666666666666663c', 'S': '3e6060603c0606067c',
        't': '18187e18181818180e', 'r': '00006c766060606060',
        'o': '00003c66666666663c', 'n': '00007c666666666666',
        'g': '00003e666666663e067c',
    }
    pen = mid - (sum(9 if c in "ARM" else 8 for c in model)-1)//2
    for ch in model:
        for row,bits in enumerate(bytes.fromhex(glyphs[ch])):
            for col in range(7):
                if bits & (64 >> col):
                    box(pen+col, y+24+row, 1, 1, 10 if ch in 'ARM' else accent)
        pen += 9 if ch in 'ARM' else 8


for x in (0,319):
    box(x,0,1,H,10)
for y in (0,239):
    box(0,y,W,1,10)
for x in (16,300):
    box(x,25,4,1,7)
    box(x,138,4,1,7)
for i in range(3):
    x = 16 + 5*i
    poly(5+i,(x,19),(x+3,12),(x+6,12),(x+3,19))
text(37,12,'RiscPC /MiSTer FPGA',9)
text(257,12,'V0.0.88M',13)
landscape()
bird()
credit('Code by:', 'SIDKidd64 & AIce')
credit('Icebird Logo by:', 'gizmo64k', right=True)
badge(79,142)
processor(64,181,'ARM610',7)
processor(160,181,'ARM710',15)
processor(256,181,'StrongARM',13)
text(16,220,'640X480',9)
text(91,220,'WIN+F12 / START DESKTOP',7)
text(263,220,'ICEBIRD',9)

assert len(palette) <= 128 and all(max(row) < len(palette) for row in pixels)
# 8 x 4 source pixels per tile, 64 map entries per row in the RTL.
# A single 32 KiB ROM keeps all original colours within the M10K budget.
tiles = {}
mapping = []
for ty in range(0, H, 4):
    for tx in range(0, W, 8):
        tile = bytes(v for row in pixels[ty:ty+4] for v in row[tx:tx+8])
        code = tiles.setdefault(tile, len(tiles))
        if code:
            address = (ty//4 << 6) | (tx//8)
            mapping.append(f"12'd{address}: tile_at = 10'd{code};\n")
assert len(tiles) <= 1024
Path('tiles.vh').write_text(''.join(mapping))
rom = b''.join(tiles).ljust(32768, bytes(1))
Path('card.mem').write_text(''.join(f'{v:02x}\n' for v in rom))
Path('palette.vh').write_text(''.join(
    f"7'h{i:x}: colour = 24'h{rgb};\n" for i,rgb in enumerate(palette)))
