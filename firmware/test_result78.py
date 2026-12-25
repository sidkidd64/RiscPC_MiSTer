# SPDX-License-Identifier: GPL-2.0-only
"""Check v78 measurements, current session, affinity, and optional demo profile."""
from pathlib import Path
import subprocess
import tempfile

script=(Path(__file__).parent/'Scripts/RiscPC_Result.sh').read_text()
script=script.replace('/media/fat/games/RiscPC/RiscPC.log','guest.log').replace('sleep 10','true')
header='ROM: 4 MiB\nRiscPC v0.0.78 / RPCEmu SA-110 / 128 MiB RAM / 2 MiB VRAM / HDMI\n'
window=('Desktop window ms=30000 steps={} MIPS=40.000 native=97.3% ACK_fps=60.00 '
        'polls=0 input=0 screen=800x600/8\n')
with tempfile.TemporaryDirectory() as work:
    def report(trace):
        (Path(work)/'guest.log').write_text(trace)
        return subprocess.check_output(['sh'],cwd=work,input=script,text=True)

    for diff in (-1,0,1):
        trace=header+window.format(1200000000)*9+window.format(1200000000+diff)
        out=report(trace)
        assert ('Desktop-Ziel  40 MIPS im Dreiermittel' in out)==(diff>=0),out
        assert ('40 MIPS in allen Fenstern  Ja' in out)==(diff>=0),out
        assert '20 MIPS in allen Fenstern  Ja' in out
    # One low window followed by nine high ones fails the sustained test.
    first=report(header+window.format(1199999999)+window.format(1200000000)*9)
    assert '40 MIPS in allen Fenstern  Nein' in first
    assert 'Fenster ab 40 MIPS  9 von 10' in first
    assert '40 MIPS in allen Fenstern' not in report(header+window.format(1200000000)*9)
    for name,effective,fallback in [('RMA78','0,1',0),('VGA78','0,1',0),
                                    ('Control78','0,1',0),('Profile78','0,1',0),
                                    ('Profile78','1',1),('Profile78','unknown',1)]:
        info=f'Affinity77 requested=0,1 effective={effective} fallback={fallback} profile={name}\n'
        label=f'{name}  CPU {effective}'+(' (Fallback)' if fallback else '')
        assert label in report(info+trace).splitlines()
        assert name not in report(info+trace+header)
        assert name not in report(info+header.replace('v0.0.78','v0.0.77'))
    assert 'Profile78' not in report(info.replace('unknown','invalid')+header)
    scene='Scene78 profile ms=20000 samples=5250 complete=1 usable=1 gaps=0\n'
    assert 'Demo-Profil ab Tonstart  20.00 s  5250 Stichproben' in report(info+trace+scene)
    assert 'Demo-Profil unvollstaendig.' in report(info+trace+scene.replace('usable=1','usable=0'))
    assert 'Demo-Profil' not in report(info+trace+scene+header)
    assert 'Demo-Profil ausstehend' in report(info+trace)
    print('PASS: 78 exact desktop goals, effective mask, separate demo measurement and latest session')
