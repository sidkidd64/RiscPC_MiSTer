#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Test the optional Desktop sequence with a synthetic ARM guest, no OS ROM."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def apps_guest(code, load, expect, valid):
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
    code.extend([0xef0600c1, 0xef0400c5, 0xe3a010ff, 0xe5c21008, 0xeafffffe])


def fixture(star=True, apps=None):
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
    code.extend([0xef0600c7, 0xef0400e1])  # XWimp_Poll and Wimp_PollIdle
    if apps is None:
        code.append(0xe59021c8)  # adjacent register unsupported on Risc PC
    else:
        apps_guest(code, load, expect, apps)
    struct.pack_into('<%dI' % len(code), rom, 0x100, *code)
    return rom


def run(root, enabled, star, steps, apps=None):
    path = root / 'guest.img'
    path.write_bytes(fixture(star, apps))
    env = dict(os.environ, ICEBIRD_DESKTOP=str(enabled), ICEBIRD_SHOTS='1',
               ICEBIRD_APPS='1' if apps is not None else '0',
               ICEBIRD_BMP=str(root / 'guest.bmp'), ICEBIRD_MONO='0')
    proc = subprocess.run(sys.argv[1:] + [str(path), str(steps)], env=env,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          text=True, timeout=210)
    print(proc.stdout, end='')
    assert proc.returncode == 3
    return proc.stdout


with tempfile.TemporaryDirectory() as work:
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

        def pixels(stage, colour):
            b = (root / ('guest-' + stage + '.bmp')).read_bytes()
            return [(x,y) for y in range(256) for x in range(640)
                    if b[54+3*((255-y)*640+x):57+3*((255-y)*640+x)] == colour]
        red = bytes.fromhex('0000ff')
        assert pixels('before', red) == [(321, 127)]
        tip, = pixels('target', red)
        assert abs(tip[0]-26) <= 4 and abs(tip[1]-238) <= 3
        assert pixels('after', red) == [tip]
        assert (root / 'guest-after.bmp').read_bytes()[-1920+192:-1920+216] == bytes(24)
    print('PASS: icon guard, guest cursor feedback, single Select click and response capture')
