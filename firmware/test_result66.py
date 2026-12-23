# SPDX-License-Identifier: GPL-2.0-only
"""Run the actual SD result script on temporary logs without any MiSTer devices."""
from pathlib import Path
import subprocess
import tempfile

script = (Path(__file__).parent / 'Scripts/RiscPC_Result.sh').read_text()
script = script.replace('log=/media/fat/games/RiscPC/RiscPC.log', 'log=fixture.log')
script = script.replace('sleep 10', 'true')
header = 'RiscPC v0.0.66 / RPCEmu SA-110 / 128 MiB RAM / 2 MiB VRAM / HDMI\n'

def window(steps, ms=30000, polls=0, events=0):
    return (f'Desktop window ms={ms} steps={steps} MIPS={steps/(1000*ms):.3f} '
            f'native=98.0% ACK_fps=60.00 polls={polls} input={events} screen=640x480/8\n')

with tempfile.TemporaryDirectory() as root:
    def result(lines):
        (Path(root)/'fixture.log').write_text(header + lines)
        return subprocess.check_output(['sh'], input=script, text=True, cwd=root)
    low = window(420000000)
    high = window(540000000)
    equal = window(450000000)
    for stop in (window(420000000,events=1), window(420000000,polls=1),
                 'Desktop series ended mode\n', 'Desktop series ended gap\n',
                 'HDMI VIDC20 320x256 2bpp\n', 'Desktop window ms=0\n'):
        out = result(low*3 + stop + high*4)
        assert '14.000 MIPS' in out and '15 MIPS erreicht' not in out
        assert 'Noch keine 3' in result(low*2 + stop + high*4)
        assert '18.000 MIPS' in result(low*2 + stop + header + high*4)
    for delta in (-1, 0, 1):
        out = result(low + equal*2 + window(450015000+delta,30001))
        assert ('15 MIPS erreicht' in out) == (delta >= 0)
        assert 'Fenster ab 15 MIPS  %d von 4' % (2+(delta>=0)) in out
    assert 'Dauertest ab 10' in result(equal*9)
    assert 'Gesamt 300 s  15.000 MIPS' in result(equal*10)
    assert '15 MIPS in allen Fenstern  Ja' in result(equal*10 + window(30,events=1))
    slow = window(449999999)
    out = result(equal*3+slow+high*6+window(1,events=1)+high*10)
    assert '9 von 10' in out and '15 MIPS in allen Fenstern  Nein' in out
    assert 'Desktop-Ziel  15 MIPS erreicht' in out
    assert 'Dauertest ab 10' in result(high*9+high.replace('60.00','0.00')+high)
    assert 'Dauertest ab 10' in result(high*10+header+equal*3)
    print('PASS: rolling initial desktop series, exact goal, mode and input boundaries, late demos, fresh boot')
