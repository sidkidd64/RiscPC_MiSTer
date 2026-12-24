# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import subprocess
import tempfile

script=(Path(__file__).parent/'Scripts/RiscPC_Result.sh').read_text()
script=script.replace('/media/fat/games/RiscPC/RiscPC.log','guest.log').replace('sleep 10','true')
header='RiscPC v0.0.69 / RPCEmu SA-110 / 128 MiB RAM / 2 MiB VRAM / HDMI\n'
good=('Desktop window ms=30001 steps=480016000 MIPS=16.000 native=97.3% '
      'ACK_fps=60.00 polls=0 input=0 screen=640x480/8\n')
below=good.replace('480016000','480015999')
busy=good.replace('input=0','input=2')
with tempfile.TemporaryDirectory() as root:
    def run(lines):
        (Path(root)/'guest.log').write_text(header+lines)
        return subprocess.check_output(['sh'],input=script,cwd=root,text=True)
    mixed=run(good*9+below+busy+good)
    assert 'Fenster ab 16 MIPS  9 von 10' in mixed and '16 MIPS in allen Fenstern  Nein' in mixed
    assert '15 MIPS in allen Fenstern  Ja' in mixed
    assert '16 MIPS in allen Fenstern  Ja' in run(below*10+header+good*10)
    assert '16 MIPS in allen Fenstern' not in run(good*9)
    print('PASS: exact 16 MIPS threshold, input, session reset and duration')
