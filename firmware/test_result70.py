# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import tempfile
import subprocess

src=Path(__file__).parent
script=(src/'Scripts/RiscPC_Result.sh').read_text().replace('/media/fat/games/RiscPC/RiscPC.log','guest.log').replace('sleep 10','true')
header='RiscPC v0.0.70 / RPCEmu SA-110 / 128 MiB RAM / 2 MiB VRAM / HDMI\n'
def window(steps):
    return ('Desktop window ms=30000 steps=%d MIPS=%.3f native=97.3%% ACK_fps=60.00 '
            'polls=0 input=0 screen=640x480/8\n')%(steps,steps/30000000)
with tempfile.TemporaryDirectory() as work:
    def run(text):
        (Path(work)/'guest.log').write_text(header+text)
        return subprocess.check_output(['sh'],cwd=work,input=script,text=True)
    windows=window(570000000)*6+window(599999999)+window(600000000)*3
    trace=('CPU rewatch enabled=1 samples=2 hot=9 live=9 matched=4 armed=4 top_pc=00000000 top_hits=5\n'
           'RMA utility phase=after largest=131072 free=196608 steps=9000\n'
           'Guest diagnostic marker=rma_text pc=00000000 steps=9001\n'
           'Guest diagnostic marker=postmortem pc=00000000 steps=9002\n')
    a=run(windows+trace)
    assert '19 MIPS  10 von 10' in a and '20 MIPS  3 von 10' in a
    assert 'erneut beobachtet  4' in a and 'frei 192.0 KiB  groesster Block 128.0 KiB' in a
    assert 'Hinweis auf RMA-Fehler' in a
    assert run(windows+trace+header+windows)==run(windows)
    print('PASS: 19/20 MIPS boundaries, rewatch, SWI readback, guest errors and session reset')
    auto='RMA auto requested=135168 pc=00001000 steps=9000\n'
    assert 'Rueckkehr offen' in run(auto)
    assert 'bestaetigt' in run(auto+'RMA auto result=ok pc=00001004 steps=9148\n')
    assert 'bestaetigt' not in run(auto+'RMA auto result=error pc=00001004 steps=9148\n')
    assert '20 MIPS in allen Fenstern  Nein' in run(windows)
    assert '20 MIPS in allen Fenstern  Ja' in run(window(600000000)*10)
    print('PASS: RMA result and sustained desktop threshold')
    svga=window(600000000).replace('640x480','800x600')
    assert 'RiscPC 800x600 256 Farben' in run(svga*10)
    assert '20 MIPS in allen Fenstern  Ja' in run(svga*10)
    assert '20 MIPS in allen Fenstern' not in run(svga*9+window(600000000))
    assert '20 MIPS in allen Fenstern' not in run(window(600000000)*9+svga)
    assert '20 MIPS in allen Fenstern' not in run(svga*9+'HDMI VIDC20 640x480 8bpp\n'+svga)
    print('PASS: VGA and SVGA sustained results never mix')
