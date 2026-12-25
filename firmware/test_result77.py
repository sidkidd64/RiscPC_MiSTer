# SPDX-License-Identifier: GPL-2.0-only
"""Verify exact desktop threshold, affinity readback and session isolation."""
from pathlib import Path
import subprocess
import tempfile

script=(Path(__file__).parent/'Scripts/RiscPC_Result.sh').read_text()
script=script.replace('/media/fat/games/RiscPC/RiscPC.log','guest.log').replace('sleep 10','true')
header='RiscPC v0.0.77 / RPCEmu SA-110 / 128 MiB RAM / 2 MiB VRAM / HDMI\n'
window=('Desktop window ms=30000 steps={} MIPS=20.000 native=97.3% ACK_fps=60.00 '
        'polls=0 input=0 screen=800x600/8\n')
with tempfile.TemporaryDirectory() as work:
    def report(trace):
        (Path(work)/'guest.log').write_text(trace)
        return subprocess.check_output(['sh'],cwd=work,input=script,text=True)

    for diff in (-1,0,1):
        trace=header+window.format(600000000)*9+window.format(600000000+diff)
        out=report(trace)
        assert ('20 MIPS erreicht' in out)==(diff>=0),out
        assert ('20 MIPS in allen Fenstern  Ja' in out)==(diff>=0),out
    for name,effective,fallback in [('RMA77','0,1',0),('VGA77','0,1',0),
                                     ('Control77','0,1',0),('Pin77','0',0),
                                     ('Pin77','0,1',1),('Pin77','1',1),('Pin77','unknown',1)]:
        requested='0' if name=='Pin77' else '0,1'
        info=f'Affinity77 requested={requested} effective={effective} fallback={fallback} profile={name}\n'
        label=f'{name}  CPU {effective}'+(' (Fallback)' if fallback else '')
        assert label in report(info+trace).splitlines()
        assert name not in report(info+trace+header)
        assert name not in report(info+header.replace('v0.0.77','v0.0.76'))
    assert 'Pin77' not in report(info.replace('unknown','invalid')+header)
    stream=('CPU stream active=1 hz=41666 ms=654496 gaps=2 steps=11521077600\n'
            'Motion75 ms=500 first=0 changed=12 repeat=18 peak_ms=43 phase=play\n'
            'Sound75 signal=1 lead_ms=32040 span_ms=156020 tail_ms=257\n'
            'CPU stream active=0 hz=20833 ms=842813 gaps=2 steps=14559343600\n')
    out=report(trace+stream)
    assert 'PCM-Luecken  0' in out and '24.00 Bildaenderungen/s' in out and '\\n' not in out
    print('PASS: 77 exact desktop goal, effective mask, fallback, session reset and motion summary')
