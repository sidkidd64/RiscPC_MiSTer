#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Test the optional Desktop sequence with a synthetic ARM guest, no OS ROM."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def apps_guest(code, load, expect, valid, rom, paint, draw):
    # Synthetic bar with simple blocks of the measured pixel counts. No
    # OS artwork is used. Change one pixel in the negative test.
    load(5, 0x02000000 + 222*80)
    for y, count in [(222, 40), (230, 40), (231, 40), (232, 40), (233, 40),
                     (234, 28), (244, 34), (246, 40), (247, 40),
                     (248, 34 if valid else 33), (255, 40)]:
        for i in range(5):
            n = min(8, max(0, count - i*8))
            code.extend([0xe3a01000 | ((1 << n)-1), 0xe5c51000 | ((y-222)*80 + 1+i)])

    # Cursor origin is (300,127), but column 21 contains the first ink.
    load(4, 0x10003800)
    for off, value in [(0, 0), (4, 1 << 10), (8, 0)]:
        load(1, value)
        code.append(0xe5841000 | off)
    for value in (0x10000000, 0xffffff, 0, 0x8600012c, 0x9600007f, 0x9700008a):
        load(1, value)
        code.append(0xe5831000)
    load(8, 0x8600012c)
    load(9, 0x9600007f)
    load(11, 0x9700008a)
    load(10, 0x03310000)
    code.append(0xe59a1000)
    expect(1, 0x70)

    # Act like a guest driver. Sample both wrapping counters and move the
    # actual VIDC registers by signed dx and -dy/2, without host assistance.
    skip = len(code)
    code.append(0)  # Branch around this reusable click subroutine.
    loop = len(code)
    load(12, 10000)
    code.extend([0xe25cc001, 0x1afffffd,
                 0xe59060a0, 0xe59070a4,
                 0xe1a06806, 0xe1a07807,  # LSL 16
                 0xe0881846, 0xe5831000,  # HCSR + (r6 ASR 16)
                 0xe04918c7, 0xe5831000,  # VCSR - (r7 ASR 17)
                 0xe04b18c7, 0xe5831000,  # VCER - (r7 ASR 17)
                 0xe5da1000, 0xe3510030])
    code.append(0x1a000000 | ((loop-len(code)-2) & 0xffffff))
    code.append(0xe59a1000)
    expect(1, 0x30)
    # Detect release via a word and a byte, then mark the response frame.
    code.extend([0xe59a1000, 0xe3510070, 0x1afffffc, 0xe5da1000])
    expect(1, 0x70)
    code.append(0xe1a0f00e)  # MOV pc,lr
    code[skip] = 0xea000000 | (len(code)-skip-2)

    def click():
        load(0, 0x03200000)
        code.append(0xeb000000 | ((loop-len(code)-2) & 0xffffff))

    click()
    code.extend([0xef0600c1, 0xef0400c5, 0xe3a010ff, 0xe5c21008])
    if paint is not None:
        paint_guest(code, load, click, rom, paint)
    if draw is not None:
        draw_guest(code, load, click, rom, draw)
    code.append(0xeafffffe)


def paint_guest(code, load, click, rom, valid):
    # Synthetic pixel counts for the file, then a different bar icon and
    # dialog position. The guest controls what appears after each release.
    def row(x, y, width):
        load(5, 0x02000000 + 80*y + x//8)
        for i in range(0, width, 8):
            bits = (1 << min(8, width-i))-1
            code.extend([0xe3a01000 | bits, 0xe5c51000 | (i//8)])

    for y in (10, 75, 46, 47, 48, 65, 66, 67):
        row(120, y, 48)
    row(120, 49, 27)
    row(120, 68, 3 if valid else 2)

    click()
    # Selecting the file changes its appearance. Neither axis may move
    # between the two clicks. Spin on mismatch, so no task starts.
    code.extend([0xe3a01000, 0xe5c51000, 0xe1a04006, 0xe1a05007])
    click()
    code.extend([0xe1560004, 0x1afffffe, 0xe1570005, 0x1afffffe])

    # Keep code and hardware identity mapped. Access the data blocks via
    # a separate ROM alias like the one used by the desktop.
    for section in (0, 0x20, 0x32, 0x33, 0x34, 0x38, 0x100):
        load(0, 0x10024000 + 4*section)
        load(1, ((section if section != 0x38 else 0) << 20) | 0xc02)
        code.append(0xe5801000)
    load(0, 0x10024000)
    load(1, 1)
    load(7, 0x127d)
    code.extend([0xee020f10, 0xee031f10, 0xee017f10])
    alias = 0x03800000

    # Mock Wimp data blocks. The SWI vector simply returns to the guest.
    for addr, label in [(0x8000, b'Paint'), (0x8010, b'!paint'),
                        (0x8020, b'Create new sprite\r'), (0x8040, b'OK\r'),
                        (0x8050, b'newsprite')]:
        rom[addr:addr+len(label)] = label
    struct.pack_into('<9i', rom, 0x8100, -1, 0, 0, 64, 64, 0x310a, alias+0x8010, 1, 1)
    load(0, 310)
    load(1, 0x4b534154)  # TASK
    # Bad pointers must not cause MMU faults or issue IOMD reads. The
    # third call is the only one with a readable Paint task name.
    for addr in (0x07000000, 0x032001c8, alias+0x8000):
        load(2, addr)
        code.append(0xef0600c0)  # XWimp_Initialise
    load(1, alias+0x8100)
    code.append(0xef0600c2)  # XWimp_CreateIcon
    for y in range(230, 246):
        row(504, y, 32)
    click()

    box = (338, 300, 902, 820, 0, 8)
    struct.pack_into('<6i', rom, 0x8200, *box)
    struct.pack_into('<I12xI8xI4iII', rom, 0x8200+56, 0x101, alias+0x8020, 35,
                     430, -496, 536, -428, 0x1701313d, alias+0x8040)
    struct.pack_into('<8i', rom, 0x8800, 0x1234, *box, -1)
    struct.pack_into('<8i', rom, 0x8820, 0x1235, *box, -1)
    load(0, 0x1234)  # handle returned by XWimp_CreateWindow
    load(1, alias+0x8200)
    code.append(0xef0600c1)
    load(1, alias+0x8800)
    code.append(0xef0600c5)
    for y in range(164, 172):
        row(400, y, 16)
    click()

    # Exercise the StrongARM indirect SWI veneer, then mark the response.
    for reg, value in [(0, 0x10f), (1, 0x10010000), (2, alias+0x8050), (3, 0),
                       (4, 640), (5, 256), (6, 0), (12, 0x2002e)]:
        load(reg, value)
    code.append(0xef020071)  # XOS_CallASWIR12, SpriteOp 15 (create)
    load(0, 0x118)
    code.append(0xef020071)  # SpriteOp 24 (select)
    load(1, alias+0x8820)
    code.append(0xef0600c5)
    row(128, 0, 8)


def draw_guest(code, load, click, rom, redraw):
    # Mock editor with a real, independent mode 0 sprite in guest RAM.
    # Use flat blocks for tool and swatch signatures, no Paint artwork.
    def copy(src, dest, data):
        rom[src:src+len(data)] = data
        load(0, src)
        load(1, dest)
        load(5, len(data)//4)
        code.extend([0xe4902004, 0xe4812004, 0xe2555001, 0x1afffffb])

    load(1, 0x03808800)
    code.append(0xef0600c6)  # close Create new sprite
    screen = bytearray(80 * 176)
    for left, y, width, height in [(104, 54, 316, 1), (192, 95, 214, 1),
                                   (426, 55, 30, 15), (460, 56, 19, 1),
                                   (200, 158, 136, 2)]:
        for row in range(y, y+height):
            for x in range(left, left+width):
                screen[80*row+x//8] |= 1 << (x % 8)
    copy(0x10000, 0x02000000, screen)
    size = 60 + 2*20480
    area = struct.pack('<5I12s11I', 16+size, 1, 16, 16+size, size, b'newsprite',
                       19, 255, 0, 31, 60, 60+20480, 0, 0, 0, 0xffffff00, 0xffffff00)
    copy(0x20000, 0x10010000, area + b'\xff'*(size-60))

    load(3, 0x03400000)
    click()
    # Require the swatch click within 4 x 3 pixels of (440,62). r6 and
    # r7 are the last counters, shifted left by 16 in the click routine.
    code.extend([0xe1a01846, 0xe2411073, 0xe3510008, 0x8afffffe,
                 0xe1a018c7, 0xe241103e, 0xe3510006, 0x8afffffe])
    load(1, 0x02000000 + 62*80 + 55)
    code.extend([0xe3a05000, 0xe5c15000])  # highlight the black entry

    # The SWI vector now implements only SpriteOp 42, returning as before
    # for the other calls. Clear the addressed bit in the sprite image
    # using the bottom-left coordinates, without touching video memory.
    handler = [
        0xe240dc02, 0xe35d002a, 0x11b0f00e,      # r0 == 512+42?
        0xe264d0ff, 0xe08dd10d,                  # r13 = (255-y)*5
        0xe1a0c1a3, 0xe08cc20d, 0xe28cc03c,      # r12 = x/8 + row*80 + 60
        0xe203d007, 0xe3a05001, 0xe1a0dd15,      # r13 = 1 << (x & 7)
        0xe7d2500c, 0xe1c5500d, 0xe7c2500c,      # LDRB, BIC, STRB
        0xe3a05000, 0xe186d827, 0xe1b0f00e]      # remember counters, return
    struct.pack_into('<I', rom, 8, 0xea000000 | ((0x9000-16)//4))
    struct.pack_into('<%dI' % len(handler), rom, 0x9000, *handler)
    load(0, 0x22a)
    load(1, 0x10010000)
    load(2, 0x10010010)
    loop = len(code)
    load(12, 10000)
    code.extend([0xe25cc001, 0x1afffffd])
    load(3, 0x03200000)
    code.extend([0xe59360a0, 0xe59370a4, 0xe1a06806, 0xe1a07807])
    load(3, 0x03400000)
    code.extend([0xe088c846, 0xe583c000, 0xe049c8c7, 0xe583c000, 0xe04bc8c7, 0xe583c000,
                 0xe5dac000, 0xe35c0030, 0x13e0d000])  # Select held?
    code.append(0x1a000000 | ((loop-len(code)-2) & 0xffffff))
    code.extend([0xe186c827, 0xe15d000c])  # ignore stationary repeats
    code.append(0x0a000000 | ((loop-len(code)-2) & 0xffffff))
    # Paint one pixel per changed sample. Deliberately put the hot spot
    # one pixel left of the visible tip and reject off-canvas presses.
    code.extend([0xe3a030dc, 0xe0833846, 0xe3a040b7, 0xe08448c7,
                 0xe353000c, 0x3afffffe, 0xe3530f4d, 0x2afffffe,
                 0xe35400da, 0x3afffffe, 0xe35400fc, 0x8afffffe,
                 0xef02002e])
    if redraw:
        # Redraw at (100+x,310-y) from the sprite's bottom-left coords.
        # The video palette is inverted, so a black pixel sets a bit.
        code.extend([0xe2833064, 0xe2644f4d, 0xe2844002, 0xe0844104,
                     0xe1a0c1a3, 0xe08cc204, 0xe28cc402, 0xe2033007,
                     0xe3a04001, 0xe5dc5000, 0xe1855314, 0xe5cc5000, 0xe3a05000])
    code.append(0xea000000 | ((loop-len(code)-2) & 0xffffff))


def fixture(star=True, apps=None, paint=None, draw=None, *, hdmi=False):
    rom = bytearray(4 << 20)
    struct.pack_into('<I', rom, 0, 0xea00003e)   # branch to 0x100
    struct.pack_into('<I', rom, 8, 0xe1b0f00e)   # synthetic SWI return
    # IRQ handler samples status and masked requests before and after KBDDAT.
    struct.pack_into('<6I', rom, 0x18,
                     0xe5d07008, 0xe5d08024, 0xe5d06004, 0xe5d09024,
                     0xe2855001, 0xe25ef004)   # ++r5, SUBS pc,lr,#4
    code = []

    def load(reg, value):
        code.extend([0xe59f0000 | reg << 12, 0xea000000, value])

    def write(offset, byte):
        code.extend([0xe3a01000 | byte, 0xe5c01000 | offset])

    def expect(reg, byte):
        # A failed comparison spins at a distinct PC until the diagnostic stop.
        code.extend([0xe3500000 | reg << 16 | byte, 0x1afffffe])

    def delay():
        load(10, 1400000)
        code.extend([0xe25aa001, 0x1afffffd])   # 2.8 million steps

    load(0, 0x03200000)
    load(2, 0x02000000)
    load(3, 0x03400000)
    for value in (0xe0001414, 0x83000000, 0x84000280, 0x93000000,
                  0x94000100, 0x10000000, 0, 0xffffff):
        load(1, value)
        code.append(0xe5831000)
    code.append(0xe58021dc)  # VIDINIT
    load(1, 0x02027800)
    code.append(0xe58011d4)  # VIDEND
    if hdmi:
        write(0x1e0, 0x78)  # Show the prompt before the first cursor reload.
    # Ten dummy character cells and a prompt, no OS font or screenshot.
    for x in range(10):
        code.extend([0xe3a01001, 0xe5c21000 | (40*80+x)])
    load(4, 0x02000000 + 56*80)
    if star:
        for y, row in enumerate((0, 24, 126, 60, 126, 24, 0, 0)):
            code.extend([0xe3a01000 | row, 0xe5c41000 | (y*80)])

    code.append(0xe3a05000)  # r5 = RX interrupt count
    write(8, 8)
    write(0x28, 0x80)
    write(4, 0xf4)
    delay()  # Leave the ACK unread while the prompt is recognised.
    code.append(0xe321f053)  # SVC32, enable interrupts
    expected = [0xfa]
    for key in (0x23, 0x24, 0x1b, 0x42, 0x2c, 0x44, 0x4d, 0x5a):
        expected.extend([key, 0xf0, key])
    for n, byte in enumerate(expected, 1):
        code.extend([0xe3550000 | n, 0x1afffffd])  # wait for IRQ
        expect(6, byte)
        expect(7, 0xa8 if bin(byte).count('1') % 2 else 0xac)
        expect(8, 0x80)
        expect(9, 0)
        if n == 22:  # seven complete keys plus ACK, mark pre-Return frame
            code.extend([0xe3a01001, 0xe5c21000])
        if n == 23:  # Return make, before key-up
            code.extend([0xe3a01003, 0xe5c21000, 0xef020005])  # XOS_CLI

    # Latch a flyback while IRQ A is masked, then check delivery and clear.
    code.append(0xe321f0d3)
    delay()
    expect(5, 25)
    code.append(0xe5d01014)
    expect(1, 0)
    write(0x18, 8)
    code.append(0xe5d01014)
    expect(1, 8)
    write(0x14, 8)
    code.append(0xe5d01014)
    expect(1, 0)
    # The first flyback is over. Keep a separate CURSCUR until the next edge.
    write(0x1e0, 0x78)
    load(1, 0xe0000007)
    code.extend([0xe58011c0, 0xe59011c0])
    expect(1, 7)
    load(1, 0xe0000041)
    code.extend([0xe58011c4, 0xe59011c4])
    expect(1, 0x41)
    # Replay STR r0,[r12,#0x1c4] with the observed SIMM0 address.
    code.append(0xe1a0c000)
    load(0, 0x10003800)
    code.extend([0xe58c01c4, 0xe59c11c4, 0xe1510000, 0x1afffffe])
    code.extend([0xe1a04000, 0xe1a0000c, 0xe59011c0])
    expect(1, 7)
    for offset, value in [(0, 0xe4), (4, 0xc0000000), (8, 1)]:
        load(1, value)
        code.append(0xe5841000 | offset)
    for value in (0x500000ff, 0x6000ff00, 0x70ff0000,
                  0x86000003, 0x96000001, 0x97000003):
        load(1, value)
        code.append(0xe5831000)
    # Poll the next IOCR pulse and ensure the IRQ survives its falling edge.
    code.extend([0xe5d01000, 0xe3110080, 0x0afffffc,
                 0xe5d01000, 0xe3110080, 0x1afffffc, 0xe5d01014])
    expect(1, 8)
    code.extend([0xe59011c0, 0xe1510004, 0x1afffffe])  # CURSCUR == r4
    code.extend([0xe59011c4, 0xe1510004, 0x1afffffe])  # CURSINIT unchanged
    if hdmi:
        code.append(0xef0600c0)  # XWimp_Initialise
    code.extend([0xef0600c7, 0xef0400e1])  # XWimp_Poll and Wimp_PollIdle
    if hdmi:
        code.append(0xeafffffe)  # Keep the final scanout stable.
    elif apps is None:
        code.append(0xe59021c8)  # adjacent register unsupported on Risc PC
    else:
        apps_guest(code, load, expect, apps, rom, paint, draw)
    assert 0x100 + 4*len(code) <= 0x8000
    struct.pack_into('<%dI' % len(code), rom, 0x100, *code)
    return rom


def run(root, enabled, star, steps, apps=None, paint=None, draw=None):
    path = root / 'guest.img'
    path.write_bytes(fixture(star, apps if paint is None else True, paint, draw))
    env = dict(os.environ, ICEBIRD_DESKTOP=str(enabled), ICEBIRD_SHOTS='1',
               ICEBIRD_APPS='1' if apps is not None else '0',
               ICEBIRD_PAINT='1' if paint is not None and draw is None else '0',
               ICEBIRD_DRAW='1' if draw is not None else '0',
               ICEBIRD_BMP=str(root / 'guest.bmp'), ICEBIRD_MONO='0')
    proc = subprocess.run(sys.argv[1:] + [str(path), str(steps)], env=env,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          text=True, timeout=210)
    print(proc.stdout, end='')
    assert proc.returncode == 3
    return proc.stdout


def red_pixels(root, stage):
    b = (root / ('guest-' + stage + '.bmp')).read_bytes()
    return [(x,y) for y in range(256) for x in range(640)
            if b[54+3*((255-y)*640+x):57+3*((255-y)*640+x)] == b'\0\0\xff']


def drawing(root, stage):
    b = (root / ('guest-paint-' + stage + '.bmp')).read_bytes()
    return {(x, y) for y in range(58, 93) for x in range(112, 408)
            if b[54+3*((255-y)*640+x):57+3*((255-y)*640+x)] == bytes(3)}


# Run these long synthetic guest cases on a native build. The separate
# QEMU regression continues to exercise the ARMv7 binary through Paint OK.
if __name__ == '__main__' and sys.argv[1:2] == ['--draw']:
    del sys.argv[1]
    for redraw in (False, True):
        with tempfile.TemporaryDirectory() as work:
            root = Path(work)
            log = run(root, 0, True, 3400000000 if redraw else 1150000000,
                      paint=True, draw=redraw)
            assert 'STOP instruction limit' in log
            assert not drawing(root, 'result')
            assert log.count('Draw black Select down') == 1
            if not redraw:
                # A sprite write without a screen update must time out
                # and release Select, even with working cursor feedback.
                assert 'Draw phase=blocked' in log and 'Draw blocked pen feedback timeout' in log
                assert 'sprite_calls=1 sprite_changes=1 final_match=0' in log
                assert 'Draw pen guest read Select up' in log
                assert 'Draw diagonal verified' not in log
                assert not (root / 'guest-paint-diagonal.bmp').exists()
                continue
            assert 'Draw phase=done strokes=11 diagonal=25 pixels=390' in log
            assert 'sprite_calls=390 sprite_changes=390 final_match=1' in log
            assert 'Draw diagonal verified' in log and 'Draw ICEBIRD verified' in log
            assert log.count('Draw pen Select down') == log.count('Draw pen Select up') == 11
            line = {(141+i, 86-i) for i in range(25)}
            assert drawing(root, 'diagonal') == line
            result = drawing(root, 'icebird')
            assert line <= result and len(result) == 390
            # Independent per-letter pixel counts in the captured image.
            for left, right, count in [(184, 184, 17), (196, 216, 49), (228, 248, 72),
                                       (260, 280, 82), (292, 292, 17), (304, 324, 66),
                                       (336, 356, 62)]:
                assert sum(left <= x <= right and 66 <= y <= 82 for x, y in result) == count
    print('PASS: missing redraw releases Select, 25-pixel diagonal and ICEBIRD match guest output')
    sys.exit(0)


def check_desktop(work):
    for enabled, star in [(0, True), (1, False), (1, True)]:
        root = Path(work) / ('run-%d-%d' % (enabled, star))
        root.mkdir()
        typed = root / 'guest-typed.bmp'
        if not (enabled and star):
            log = run(root, enabled, star, 5000000)
            assert 'STOP instruction limit' in log
            assert 'Desktop make=' not in log and not typed.exists()
            continue
        log = run(root, enabled, star, 80000000)
        assert 'Desktop prompt matched steps=2000000' in log
        assert 'Desktop prompt_step=2000000 read=24/24 pending=0 cancelled=0' in log
        assert 'Desktop OS_CLI=1 OS_Byte19=0 Wimp_ReportError=0 flybacks=2' in log
        assert log.count('Desktop make=') == 8
        assert 'IOMD W CURSINIT addr=032001c4 latched=10003800' in log
        assert 'Cursor CURSINIT=10003800 CURSCUR=10003800 reloads=1' in log
        assert 'BMP cursor addr=10003800 x=3 y=1 height=2 pixels=5' in log
        assert 'STOP unsupported IOMD read detail=032001c8' in log
        assert log.count('BMP checkpoint steps=') == 2  # typed + first poll
        frame = (root / 'guest-poll.bmp').read_bytes()
        assert frame == (root / 'guest.bmp').read_bytes()
        row = frame[-3840:-1920]
        assert row[9:21] == bytes.fromhex('000000 0000ff 00ff00 ff0000')
        assert row[102:105] == bytes.fromhex('ff0000')  # rightmost cursor pixel
        assert frame[-5760+9:-5760+12] == bytes.fromhex('0000ff')
        assert typed.read_bytes()[-1920:-1914] == b'\xff'*3 + b'\0'*3
        assert (root / 'guest.bmp').read_bytes()[-1920:-1914] == b'\xff'*6
    print('PASS: cursor DMA readback, flyback reload, transparency, palette and first poll BMP')
    print('PASS: prompt gating, ACK priority, 24 PS/2 bytes via IRQ, pre-Return BMP and flyback')

    # A missing pixel must suppress all input. The positive run checks that
    # APPS starts Desktop on its own and performs exactly one press/release.
    for valid in (False, True):
        root = Path(work) / ('apps-%d' % valid)
        root.mkdir()
        log = run(root, 0, True, 300000000 if valid else 90000000, apps=valid)
        assert 'STOP instruction limit' in log
        if not valid:
            assert 'Apps phase=waiting moves=0' in log and 'Apps Select down' not in log
            assert not (root / 'guest-target.bmp').exists()
            continue
        assert 'Apps icon matched' in log and 'tip=321,127' in log
        assert log.count('Apps Select down') == log.count('Apps Select up') == 1
        assert 'Apps guest read Select down value=30' in log
        assert 'Apps guest read Select up value=70' in log
        assert 'Apps phase=done' in log and 'MouseStep=2' in log
        assert 'Apps after press Wimp_CreateWindow=1 Wimp_OpenWindow=1 VRAM stores=1' in log

        assert red_pixels(root, 'before') == [(321, 127)]
        tip, = red_pixels(root, 'target')
        assert abs(tip[0]-26) <= 4 and abs(tip[1]-238) <= 3
        assert red_pixels(root, 'after') == [tip]
        assert (root / 'guest-after.bmp').read_bytes()[-1920+192:-1920+216] == bytes(24)
    print('PASS: icon guard, guest cursor feedback, single Select click and response capture')

    # PAINT alone must launch Desktop and Apps. A one-pixel mismatch in
    # the file label suppresses the double-click and every later action.
    for valid in (False, True):
        root = Path(work) / ('paint-%d' % valid)
        root.mkdir()
        log = run(root, 0, True, 800000000 if valid else 400000000, paint=valid)
        assert 'STOP instruction limit' in log
        assert log.count('Apps Select down') == log.count('Apps Select up') == 1
        assert (root / 'guest-after.bmp').exists()
        if not valid:
            assert 'Paint phase=waiting target=Paint file moves=0' in log
            assert 'Paint file Select down' not in log
            assert not (root / 'guest-paint-target.bmp').exists()
            continue
        for stage, count in [('file', 2), ('bar', 1), ('OK', 1)]:
            assert log.count('Paint %s Select down' % stage) == count
            assert log.count('Paint %s Select up' % stage) == count
            assert log.count('Paint %s guest read Select down' % stage) == count
            assert log.count('Paint %s guest read Select up' % stage) == count
        presses = [int(line.split('steps=')[1].split()[0]) for line in log.splitlines()
                   if line.startswith('Paint file Select down')]
        assert presses[1] - presses[0] == 32000000
        for stage, x, y in [('target', 142, 54), ('bar', 520, 238), ('ok', 410, 168)]:
            tip, = red_pixels(root, 'paint-' + stage)
            assert abs(tip[0]-x) <= 4 and abs(tip[1]-y) <= 3, (stage, tip)
        assert log.count('Paint task initialised') == 1
        assert 'Paint sprite created 640x256' in log and 'Paint phase=done' in log
        assert 'created=1 selected=1 opens=1 errors=0' in log
        assert (root / 'guest-paint-dialog.bmp').exists()
        result = (root / 'guest-paint-result.bmp').read_bytes()
        assert result[-1920+384:-1920+408] == bytes(24)
    print('PASS: Paint label guard, double-click, bar, dialog OK and indirect sprite creation')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as work:
        check_desktop(work)
