# SPDX-License-Identifier: GPL-2.0-only
"""Check v79 measurements, current session, affinity, and optional demo profile."""
from pathlib import Path
import subprocess
import tempfile

script=(Path(__file__).parent/'Scripts/RiscPC_Result.sh').read_text()
script=script.replace('/media/fat/games/RiscPC/RiscPC.log','guest.log').replace('sleep 10','true')
header='ROM: 4 MiB\nRiscPC v0.0.79 / RPCEmu SA-110 / 128 MiB RAM / 2 MiB VRAM / HDMI\n'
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
    for name,effective,fallback in [('RMA79','0,1',0),('VGA79','0,1',0),
                                    ('Control79','0,1',0),('Profile79','0,1',0),
                                    ('Profile79','1',1),('Profile79','unknown',1)]:
        info=f'Affinity77 requested=0,1 effective={effective} fallback={fallback} profile={name}\n'
        label=f'{name}  CPU {effective}'+(' (Fallback)' if fallback else '')
        jit = 'active=0' if name=='Control79' else 'active=1'
        mode = '78er-Kontrolle aktiv.' if name=='Control79' else 'JIT79 aktiv.'
        status = report(info+header+'JIT79 '+jit+'\n'+window.format(1200000000)*4)
        assert label in status.splitlines()
        assert mode in status
        assert '40 MIPS im Dreiermittel' in status and 'Fenster ab 40 MIPS  4 von 4' in status
        assert 'in allen Fenstern' not in status and 'Dauertest ab 10 Fenstern' in status
        assert 'JIT-Profil unklar' in report(info+header+'JIT79 active=9\n')
        assert mode not in report(info+header+'JIT79 '+jit+'\n'+header)
        assert name not in report(info+trace+header)
        assert name not in report(info+header.replace('v0.0.79','v0.0.78'))
    assert 'Profile79' not in report(info.replace('unknown','invalid')+header)
    scene='Scene78 profile ms=20000 samples=5250 complete=1 usable=1 gaps=0\n'
    assert 'Demo-Profil ab Tonstart  20.00 s  5250 Stichproben' in report(info+trace+scene)
    assert 'Demo-Profil unvollstaendig.' in report(info+trace+scene.replace('usable=1','usable=0'))
    assert 'Demo-Profil' not in report(info+trace+scene+header)
    assert 'Demo-Profil ausstehend' in report(info+trace)
    done='Desktop series ended mode\n'
    direct=report(info+header+scene+done)
    assert '3 min' not in direct and '640x480' not in direct
    assert 'Desktop nicht gemessen' in direct
    assert '640x480' in report(info+header+window.format(1200000000).replace('800x600','640x480'))
    assert '3 min' in report(info.replace('Profile79','RMA79')+header+done)
    print('PASS: 79 exact desktop goals, effective mask, separate demo measurement and latest session')
