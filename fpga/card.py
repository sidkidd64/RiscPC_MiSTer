#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build original RiscPC pixel art as a 4-bit FPGA ROM and matching palette."""
from pathlib import Path
from math import isqrt

palette = ('081226', '0e2040', '142f59', '1d4678', '245ea0', '2284c6',
           '1cafe3', '43e8ff', '96f3ff', 'd4faff', 'ffffff', '677fac',
           'adbfdd', 'ff9c46', 'ffda83', '000000')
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


# Seven rows, five bits per row. The main lettering uses wider, slanted pixels.
font = {
    'A':'0e11111f111111', 'B':'1e11111e11111e', 'C':'0f10101010100f',
    'D':'1e11111111111e', 'E':'1f10101e10101f', 'F':'1f10101e101010',
    'G':'0f10101311110f', 'H':'1111111f111111', 'I':'1f04040404041f',
    'M':'111b1515111111', 'O':'0e11111111110e', 'P':'1e11111e101010',
    'R':'1e11111e141211', 'S':'0f10100e01011e', 'T':'1f040404040404',
    'V':'11111111110a04', 'X':'11110a040a1111', 'Z':'1f01020408101f',
    '0':'0e11131519110e', '1':'040c040404040e', '2':'1e01010e10101f',
    '3':'1e01010e01011e', '4':'02060a121f0202', '6':'0e10101e11110e',
    '8':'0e11110e11110e',
    '/':'01010204081010', '.':'00000000000004', ' ':'00000000000000'
}


def text(x, y, label, c, sx=1, sy=1, gap=1, italic=False):
    for ch in label:
        for i,bits in enumerate(bytes.fromhex(font[ch])):
            for j in range(5):
                if bits & (16 >> j):
                    for dy in range(sy):
                        off = (7*sy-1-i*sy-dy)//4 if italic else 0
                        box(x+j*sx+off, y+i*sy+dy, sx, 1, c)
        x += 5*sx+gap


def landscape():
    # Arctic sky, polar sun and a band of reflected light on the water.
    for y in range(29,135):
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
    # Swept wings and folded facets of a diving kingfisher.
    poly(4,(149,83),(131,32),(173,64),(180,80))
    poly(8,(131,32),(165,66),(172,78),(173,64))
    poly(1,(86,123),(128,92),(76,78),(124,73),(146,68),(176,70),
         (189,60),(207,61),(219,71),(251,78),(214,79),(187,99),(145,107))
    poly(6,(89,119),(136,89),(174,90),(143,103))
    poly(9,(91,118),(136,89),(157,88),(130,103))
    poly(4,(80,79),(146,73),(161,92),(134,89))
    poly(7,(80,79),(146,73),(121,81))
    poly(10,(136,89),(167,73),(205,69),(210,78),(184,96),(144,104),(113,111))
    poly(8,(113,111),(154,95),(183,96),(141,104))
    poly(6,(164,80),(188,61),(205,61),(216,71),(195,72))
    poly(10,(188,61),(205,61),(214,69),(204,65),(181,67))
    poly(0,(187,71),(199,67),(213,70),(216,75),(203,75),(194,79))
    box(201,68,4,4,0)
    box(202,68,2,2,10)
    poly(14,(210,70),(220,71),(249,77),(214,75))
    poly(13,(210,75),(249,77),(214,78))
    poly(13,(202,78),(210,78),(183,96),(166,98))
    poly(14,(207,78),(182,91),(166,98),(189,81))
    poly(1,(170,79),(129,48),(70,29),(96,58),(112,65),(96,64),(119,78),(107,78),(140,91))
    poly(10,(169,78),(128,49),(71,30),(109,54),(141,74))
    poly(7,(71,30),(109,54),(154,80),(97,57))
    poly(5,(97,57),(154,80),(115,68))
    poly(8,(99,65),(154,80),(122,77))
    poly(6,(111,79),(155,80),(140,89))
    poly(4,(128,49),(169,78),(155,80),(141,74))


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
text(37,12,'RISCPC / MISTER FPGA',9)
text(263,12,'V0.0.43',13)
landscape()
bird()
text(67,151,'RISCPC',4,5,3,6,True)
text(67,148,'RISCPC',10,5,3,6,True)
for i,c in enumerate((0,1,2,3,4,5,6,7,8,9,10,12,11,14,13,15)):
    box(32+i*16,184,16,12,c)
box(32,206,256,1,3)
for i in range(17):
    box(32+i*16,204,1,5 if i%4 == 0 else 2,7 if i%4 == 0 else 5)
text(16,220,'640X480',9)
text(142,220,'60 HZ',7)
text(263,220,'F12 OSD',9)

assert len(palette) == 16 and all(max(row) < 16 for row in pixels)
Path('card.mem').write_text(''.join(f'{v:x}\n' for row in pixels for v in row))
Path('palette.vh').write_text(''.join(
    f"4'h{i:x}: colour = 24'h{rgb};\n" for i,rgb in enumerate(palette)))
