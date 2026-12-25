# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import tempfile, subprocess

script=(Path(__file__).parent/'Scripts/RiscPC_Result.sh').read_text()
script=script.replace('/media/fat/games/RiscPC/RiscPC.log','guest.log').replace('sleep 10','true')
header='RiscPC v0.0.74 / RPCEmu SA-110 / 128 MiB RAM / 2 MiB VRAM / HDMI\n'
def window(steps):
    return (f'Desktop window ms=30000 steps={steps} MIPS=20.000 native=97.3% ACK_fps=60.00 '
            'polls=0 input=0 screen=800x600/8\n')
with tempfile.TemporaryDirectory() as d:
    for diff in (-1,0,1):
        trace=(header+window(600000000)*9+window(600000000+diff)+
            'Scale74 hz=60 full=2 partial=1 skip=0 pixels=320000 avg_us=2000.0 max_us=3210 pcm_checks=31\n'
            'Scale74 hz=60 full=0 partial=0 skip=1 pixels=0 avg_us=20.0 max_us=20 pcm_checks=1\n')
        (Path(d)/'guest.log').write_text(trace)
        out=subprocess.check_output(['sh'],cwd=d,input=script,text=True)
        assert ('20 MIPS erreicht' in out)==(diff>=0),out
        assert ('20 MIPS in allen Fenstern  Ja' in out)==(diff>=0),out
        assert '60 Hz  Ausgabe 1.50 ms  max 3.21 ms' in out and 'Bildausgabe  32' in out,out
print('PASS: 20 MIPS before rounding and weighted video/PCM counters')
