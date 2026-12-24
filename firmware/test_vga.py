#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise VGA, SVGA and direct RGB with a synthetic ARM guest."""
from pathlib import Path
import os
import struct
import subprocess
import sys
import tempfile


multisync = os.environ.get("RISCPC_MONITOR") == "1"


def fixture(width, height, depth):
    rom = bytearray(4 << 20)
    struct.pack_into('<I', rom, 0, 0xea00003e)   # branch to 0x100
    struct.pack_into('<I', rom, 8, 0xe1b0f00e)   # synthetic SWI return
    # Minimal module headers for the desktop boot profile selector.
    for base, title in ((0x10e63c, b'Desktop'), (0x0faf2c, b'WindowManager')):
        struct.pack_into('<I', rom, base + 0x10, 0x40)
        rom[base + 0x40:base + 0x40 + len(title)] = title

    code = []

    def load(reg, value):
        code.extend([0xe59f0000 | reg << 12, 0xea000000, value])

    def vidc(value):
        load(1, value)
        code.append(0xe5831000)

    load(0, 0x03200000)  # IOMD
    load(2, 0x02000000)  # VRAM
    load(3, 0x03400000)  # VIDC20
    for value in (0xe0001474, 0x83000080, 0x84000300, 0x93000021,
                  0x94000201, 0x10000000):
        vidc(value)
    for i in range(256):
        # VIDC20 accepts 00BBGGRR. HDMI publishes 00RRGGBB.
        vidc(i | (i ^ 0x5a) << 8 | (255 - i) << 16)

    code.extend([0xe58021d8, 0xe58021dc])  # VIDSTART and VIDINIT
    load(1, 0x02000000 + 640*480 - 2048)
    code.append(0xe58011d4)  # VIDEND
    # Fill all pixels via guest memory operations, including the final row.
    src = 0x10000
    rom[src:src + 640*480] = bytes(range(256)) * (640*480//256)
    load(4, src)
    load(5, 640*480//4)
    code.extend([0xe4941004, 0xe4821004, 0xe2555001, 0x1afffffb])
    code.extend([0xe3a01078, 0xe5c011e0])  # enable VIDCR
    # The simulated monitor samples at each million instructions.
    def pause():
        load(4, 500000)
        code.extend([0xe2544001, 0x1afffffd])

    pause()
    # Match the measured low-resolution VIDC20 registers, including the
    # original 300 KiB ring. Also test a larger or wider desktop mode.
    limit = width*height
    left, top = 128, 33
    if (width, height, depth) == (240, 352, 32):
        # Blu selects log2bpp=5 via the OS. The VIDC20 gets CTRL code 6,
        # 120 doublewords/line and a DMA ring of two 330 KiB pages.
        vidc(0xe00014d8)
        vidc(0xf0031078)
        left, top = 26, 58
        limit = 2*240*352*4
    elif width == 800:
        vidc({8: 0xe0001474, 16: 0xe0001494, 32: 0xe00014d4}[depth])
        limit = width*height*depth//8
    elif width == 320:
        vidc({2: 0xe000143c, 4: 0xe000145c, 8: 0xe000147c}[depth])
        vidc(0xf0031000 + 5*depth)
        limit = 2*240*352*4 if height == 480 else 640*480
    load(1, 0x02000000 + limit - 2048)
    code.append(0xe58011d4)
    vidc(0x83000000 + left)
    vidc(0x84000000 + left + width)
    vidc(0x93000000 + top)
    vidc(0x94000000 + top + height)
    pause()
    code.extend([0xe3a01008, 0xe5c011e0])
    pause()
    vidc(0xe000146c)
    vidc(0xf0031050)
    vidc(0x83000080)
    vidc(0x84000300)
    vidc(0x93000021)
    vidc(0x94000201)
    load(1, 0x02000000 + 640*480 - 2048)
    code.append(0xe58011d4)
    code.extend([0xe3a01078, 0xe5c011e0])
    code.extend([0xef0600c0, 0xef0600c7, 0xef0400e1, 0xeafffffe])
    assert 0x100 + 4*len(code) <= src
    struct.pack_into('<%dI' % len(code), rom, 0x100, *code)
    return rom


def check(command, width, height, depth, native=False):
    if not command:
        raise SystemExit('Usage: test_vga.py [qemu-arm -cpu cortex-a9] riscpc-desktop')
    with tempfile.TemporaryDirectory() as work:
        rom = Path(work) / 'guest.img'
        rom.write_bytes(fixture(width, height, depth))
        env = dict(os.environ, RISCPC_SVGA73='1' if native else '0')
        proc = subprocess.run(command + ['--simulate-vga', str(rom)], timeout=90, env=env,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    print(proc.stdout, end='')
    proc.check_returncode()
    if 'Desktop prompt matched' in proc.stdout or 'HDMI VIDC20 640x480 8bpp' not in proc.stdout:
        raise SystemExit('Expected direct 640x480 8bpp desktop')
    if (f'CMOS mode=28 monitor={1 if multisync else 3} ' not in proc.stdout
            or 'startup=Desktop NoCaps=1' not in proc.stdout):
        raise SystemExit('Expected selected monitor and NoCaps')
    pos = 0
    route = 'packed-640x256' if depth < 8 else 'scaled-640x480'
    if native:
        route = 'native'
    for message in ('HDMI VIDC20 640x480 8bpp', f'HDMI VIDC20 {width}x{height} {depth}bpp',
                    'output=' + route, f'HDMI DMA VRAM stride={width*depth//8} ',
                    'HDMI blank', 'HDMI VIDC20 640x480 8bpp'):
        offset = proc.stdout.find(message, pos)
        if offset < 0:
            raise SystemExit('Missing mode transition: ' + message)
        pos = offset + len(message)
    print(f'PASS: native VGA -> {width}x{height}/{depth} {route} -> blank -> native VGA')
    pos = 0
    for call in ('Wimp_Initialise', 'Wimp_Poll', 'Wimp_PollIdle'):
        start = proc.stdout.find(call + ' first call', pos)
        if start < 0:
            raise SystemExit('Missing or out-of-order call: ' + call)
        pos = start + len(call)
    print('PASS: synthetic ARM guest, 256-colour desktop, Wimp SWIs and VGA scanout')


if __name__ == '__main__':
    if multisync:
        check(sys.argv[1:], 768, 288, 8)
        check(sys.argv[1:], 320, 480, 8)
        check(sys.argv[1:], 240, 352, 32)
    else:
        check(sys.argv[1:], 800, 600, 8)
        for depth in (8, 16, 32):
            check(sys.argv[1:], 800, 600, depth, native=True)
        for depth in (4, 2, 8):
            check(sys.argv[1:], 320, 256, depth)
