# SPDX-License-Identifier: GPL-2.0-only
"""Personal, independent editor boot disc for the 0.0.48 desktop."""
from hashlib import sha256
from pathlib import Path
import sys
import time

from archives import EXPECTED, SYSTEM_URL
from bootdisc import install


def create(target, cache):
    if target.exists():
        raise FileExistsError(f'{target} existiert bereits. Es wurde nichts ersetzt.')
    # The optional editor volume always targets the exact tested packages.
    for name, digest in EXPECTED.items():
        local = cache / name
        if local.exists() and (local.stat().st_size > 16 * 1024 * 1024 or
                               sha256(local.read_bytes()).hexdigest() != digest):
            raise ValueError(f'Bitte den Download von {name} im Setup-Ordner pruefen.')
    for attempt in range(3):
        try:
            install(target, cache, editors=True)
            return
        except RuntimeError as err:
            # Downloads already checked stay cached. A server may send a
            # temporary maintenance page in place of its archive.
            if attempt == 2:
                raise
            print('Download pausiert.', err)
            time.sleep(3 * (attempt + 1))


def main():
    if len(sys.argv) != 1:
        raise SystemExit('Usage: RiscPC-Editors.cmd')
    target = Path('Editors.hdf')
    if target.exists():
        raise SystemExit('Editors.hdf existiert bereits. Es wurde nichts ersetzt.')
    print('RiscPC v0.0.48  |  Eigenstaendige Editorplatte fuer RISC OS 3.70')
    print('Neue Datei Editors.hdf (128 MiB). Deine bisherigen Platten bleiben unveraendert.')
    print('Persoenliche Downloads von den Anbietern. Bitte deren Bedingungen beachten.')
    print('StrongED 4.69f14 und 4.70a22  https://stronged.iconbar.com/')
    print('Zap 1.48 tnk-7  https://www.tankstage.co.uk/Software/')
    print('UniBoot  https://www.riscos.com/ftp_space/370/index.htm')
    print('SparkFS  https://www.davidpilling.com/wiki/index.php/SparkFS')
    print('!System (nur CallASWI) ', SYSTEM_URL)
    print('Keine Uploads. Die ROM-Datei wird hier nicht benoetigt.')
    if input('Download starten und Editors.hdf erstellen? [j/N] ').strip().lower() not in ('ja','j','y','yes'):
        return
    try:
        create(target, Path('Setup'))
    except Exception as exc:
        print('Abbruch:', exc)
        raise SystemExit(1)
    print('Editors.hdf nach /media/fat/games/RiscPC/ kopieren. Start mit Scripts > RiscPC_Editors auf v0.0.48.')
    print('Alternativ per SSH mit dem separat mitgelieferten Editors.sh starten.')


if __name__ == '__main__':
    main()
