# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import tempfile, subprocess

script=(Path(__file__).parent/'Scripts/RiscPC_Result.sh').read_text()
script=script.replace('/media/fat/games/RiscPC/RiscPC.log','guest.log').replace('sleep 10','true')
header='RiscPC v0.0.76 / RPCEmu SA-110 / 128 MiB RAM / 2 MiB VRAM / HDMI\n'
def window(steps):
    return (f'Desktop window ms=30000 steps={steps} MIPS=20.000 native=97.3% ACK_fps=60.00 '
            'polls=0 input=0 screen=800x600/8\n')
def run(work,trace):
    (Path(work)/'guest.log').write_text(trace)
    return subprocess.check_output(['sh'],cwd=work,input=script,text=True)
start='CPU stream active=1 hz=41666 ms=654496 gaps=2 steps=11521077600\n'
end='CPU stream active=0 hz=20833 ms=842813 gaps=2 steps=14559343600\n'
motion=('Motion75 ms=100 first=1 changed=5 repeat=1 peak_ms=20 phase=lead\n'
        'Motion75 ms=500 first=0 changed=12 repeat=18 peak_ms=43 phase=play\n'
        'Motion75 ms=1500 first=0 changed=18 repeat=72 peak_ms=121 phase=play\n'
        'Sound75 signal=1 lead_ms=32040 span_ms=156020 tail_ms=257\n')
with tempfile.TemporaryDirectory() as d:
    for diff in (-1,0,1):
        trace=header+window(600000000)*9+window(600000000+diff)
        out=run(d,trace+start+motion+end)
        assert ('20 MIPS erreicht' in out)==(diff>=0),out
        assert ('20 MIPS in allen Fenstern  Ja' in out)==(diff>=0),out
        assert 'Vorlauf 32.04 s  Tonspanne 156.02 s' in out,out
        assert '15.00 Bildaenderungen/s  90 Wiederholungen' in out,out
        assert 'PCM-Luecken  0' in out,out
    for extra in (start+motion, start+end, motion, start+motion+start+end):
        assert 'Bildaenderungen/s' not in run(d,trace+extra)
    out=run(d,trace+start+motion+end+header)
    assert 'Vorlauf' not in out and 'Bildaenderungen/s' not in out
    print('PASS: weighted visible-change rate after signal, session reset and exact 20 MIPS')

    for mode,label in [('vidc16','VIDC20 im FPGA'), ('scaled','RGB332')]:
        event='HDMI VIDC20 320x480 16bpp steps=3 output='+mode+'-640x480\n'
        live='Live steps=5 screen=320x480/16 output='+mode+' layout=DE\n'
        for row in (event,live):
            assert label in run(d,trace+row)
            assert label not in run(d,trace+row+header)
    print('PASS: observed 16-bit display path, both formats, latest session only')
