# SPDX-License-Identifier: GPL-2.0-only
"""Read only complete stream sessions and preserve the original desktop run."""
from pathlib import Path
import tempfile
import subprocess

script = (Path(__file__).parent / 'Scripts/RiscPC_Result.sh').read_text()
script = script.replace('/media/fat/games/RiscPC/RiscPC.log', 'guest.log').replace('sleep 10', 'true')
header = 'RiscPC v0.0.67 / RPCEmu SA-110 / 128 MiB RAM / 2 MiB VRAM / HDMI\n'
desktop = ('Desktop window ms=30000 steps=465000000 MIPS=15.500 native=97.3% '
           'ACK_fps=60.00 polls=0 input=0 screen=640x480/8\n')
start = 'CPU stream active=1 hz=41666 ms=401000 gaps=10 steps=1000000000\n'
end = 'CPU stream active=0 hz=20833 ms=481000 gaps=13 steps=2000000000\n'
with tempfile.TemporaryDirectory() as root:
    def result(lines):
        (Path(root)/'guest.log').write_text(header + desktop*10 + lines)
        return subprocess.check_output(['sh'], input=script, text=True, cwd=root)
    out = result(start + desktop*2 + end + start.replace('gaps=10','gaps=13') + end)
    assert 'Stream-Phasen  2   PCM-Luecken  3' in out and '10 von 10' in out
    assert '15 MIPS in allen Fenstern  Ja' in out and '300 s  15.500 MIPS' in out
    assert 'PCM-Luecken  0' in result(start + end.replace('gaps=13','gaps=10'))
    for data in (start, end, start + start + end, start + end.replace('13 ', '2 '),
                 start + end.replace('gaps=13','gaps=?')):
        assert 'Stream-Messung unvollstaendig' in result(data)
    assert 'Stream-' not in result(start + header + desktop*3)
    print('PASS: stream boundaries, PCM gap deltas, incomplete sessions and reboot')
