# SPDX-License-Identifier: GPL-2.0-only
"""Check upstream RISC OS media without extracting files to the host."""
from hashlib import sha256
from pathlib import Path
import tempfile
from urllib.request import HTTPRedirectHandler, build_opener, Request
from zipfile import ZipFile

PACKAGES = {
    'StrongED.zip': ('!StrongED', (
        'https://stronged.iconbar.com/archives/releases/se470a22.zip',
    )),
    'SparkFS.zip': ('!SparkFS', (
        'https://www.davidpilling.com/sfs146.zip',
    )),
    'UniBoot.zip': ('!Boot', (
        'https://www.riscos.com/ftp_space/generic/uniboot/uniboot.zip',
    )),
}
EXPECTED = {
    'StrongED.zip': 'efeeec089133947e127670e08ad75b9bc2b94a2b7cceceef324f721126c43a74',
    'SparkFS.zip': '5321e879dad9794c40837f5e4c2064e2378646a057693b852a2a68ca8fa7ed2a',
    'UniBoot.zip': '550f872924db1d0a389136e658681c93514954484021736525997ee2ed580a8b',
}
LIMIT = 16 * 1024 * 1024


class SecureRedirect(HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        if not newurl.startswith('https://'):
            raise ValueError('Refusing to leave HTTPS')
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def inspect_archive(filename, path):
    app = PACKAGES[filename][0].casefold()
    with ZipFile(path) as z:
        if len(z.filelist) > 5000 or sum(m.file_size for m in z.filelist) > 48*1024*1024:
            raise ValueError('Archive too large')
        roots = set()
        for f in z.filelist:
            parts = f.filename.replace('\\', '/').split('/')
            if (len(parts) >= 2 and parts[-2].casefold() == app and
                    parts[-1].split(',')[0].casefold() == '!run'):
                roots.add('/'.join(parts[:-1]))
        print(filename, sha256(path.read_bytes()).hexdigest(), len(z.filelist), 'entries',
              'application roots', ascii(sorted(roots))[:250],
              'max name', max((len(p) for f in z.filelist for p in f.filename.split('/')), default=0),
              'ARC0', sum(b'ARC0' in f.extra for f in z.filelist))
        if not roots:
            raise ValueError('Missing ' + app + '/!Run')
        if z.testzip() is not None:
            raise ValueError('ZIP CRC error')
        return sorted(roots, key=lambda x: (x.count('/'), len(x), x))[0]


def acquire(filename, folder):
    path = folder / filename
    if path.exists():
        print('Local:', path)
        if path.stat().st_size > LIMIT:
            raise ValueError('File too large')
        return path, inspect_archive(filename, path)
    for url in PACKAGES[filename][1]:
        print('GET', url)
        try:
            opener = build_opener(SecureRedirect)
            req = Request(url, headers={'User-Agent': 'RiscPC-MiSTer/0.0.45 (ADFS image builder)'})
            with opener.open(req, timeout=30) as resp:
                data = resp.read(LIMIT+1)
            if len(data) > LIMIT or not data.startswith(b'PK'):
                raise ValueError('No ZIP received')
            if sha256(data).hexdigest() != EXPECTED[filename]:
                raise ValueError('Download changed, review a local copy first')
            with tempfile.TemporaryDirectory(dir=folder) as temp:
                tmp = Path(temp)/filename
                tmp.write_bytes(data)
                root = inspect_archive(filename, tmp)
                with path.open('xb') as out:
                    out.write(data)
                return path, root
        except Exception as exc:
            print(filename, 'download failed:', repr(exc)[:180])
    raise RuntimeError(f'Bitte {filename} selbst herunterladen und im Setup-Ordner ablegen.')


if __name__ == '__main__':
    # CI smoke check only. No redistribution of the fetched archives.
    with tempfile.TemporaryDirectory() as work:
        for name in PACKAGES:
            try:
                path, root = acquire(name, Path(work))
                with ZipFile(path) as z:
                    print('Layout', name, ascii(sorted({p.split('/')[0] for p in z.namelist()}))[:220])
                    print('Methods', sorted({f.compress_type for f in z.filelist}))
                    print('Long leaves', ascii([p for p in z.namelist()
                          if any(len(part)>10 for part in p.split('/'))][:10]))
                    print('Neighbours', ascii(sorted({p for p in z.namelist()
                          if p.count('/') <= 2 and (p.startswith('StrongED/') or
                          p.startswith('26Bit/'))}))[:400])
                    import re
                    for p in z.namelist():
                        if p.casefold() in ('readme', '!readme', '26bit/readme', (root+'/!run').casefold()):
                            text = z.read(p).decode('latin1')
                            print('Requirements', p, ascii(re.findall(
                                r'(?i)RMEnsure\s+\w+\s+[\d.]+|RISC OS [0-9][.0-9]+|26bit[.a-z_]*', text))[:480])
            except Exception as exc:
                print('Unavailable', name, repr(exc)[:180])
