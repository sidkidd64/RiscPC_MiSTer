# SPDX-License-Identifier: GPL-2.0-only
"""Check upstream RISC OS media without extracting files to the host."""
from hashlib import sha256
from pathlib import Path
import tempfile
from urllib.request import HTTPRedirectHandler, build_opener, Request
from zipfile import ZipFile

from adfs import arc0

PACKAGES = {
    'StrongED.zip': ('!StrongED', (
        'https://stronged.iconbar.com/archives/releases/se470a22.zip',
    )),
    'StrongED469.zip': ('!StrongED', (
        'https://stronged.iconbar.com/archives/releases/se469f14.zip',
    )),
    'ZapComplete.zip': ('!Zap', (
        'https://www.tankstage.co.uk/Software/ZapComplete.zip',
    )),
    'SparkFS.zip': ('!SparkFS', (
        'https://www.davidpilling.com/sfs146.zip',
    )),
    'UniBoot.zip': ('!Boot', (
        'https://www.riscos.com/ftp_space/generic/uniboot/uniboot.zip',
    )),
}
EXPECTED = {
    'ZapComplete.zip': '6d5d572f1686cf532b3147136382f0d84814afcf7dcb30099cb88197a9965ed3',
    'StrongED.zip': 'efeeec089133947e127670e08ad75b9bc2b94a2b7cceceef324f721126c43a74',
    'StrongED469.zip': '4738eed9a7d91cbdfbc196c7673ed0c69bc88df4314bc10ce35052b50f8a736c',
    'SparkFS.zip': '5321e879dad9794c40837f5e4c2064e2378646a057693b852a2a68ca8fa7ed2a',
    'UniBoot.zip': '550f872924db1d0a389136e658681c93514954484021736525997ee2ed580a8b',
}
LIMIT = 16 * 1024 * 1024
SYSTEM = 'PlingSystem.zip'
SYSTEM_URL = 'https://www.riscosopen.org/zipfiles/platform/common/PlingSystem.zip'
# ROOL refreshes the containing archive. Pin the exact module we import
# instead. Do not copy any of the other files into the guest.
CALLASWI = '!System/310/Modules/CallASWI'
CALLASWI_SHA256 = 'b1fd861a67ef67ce3795de4e1db5e6ae240e471031faa853df5dfa93740df2ad'


class SecureRedirect(HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        if not newurl.startswith('https://'):
            raise ValueError('Refusing to leave HTTPS')
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def read_callaswi(archive):
    matches = [f for f in archive.infolist() if f.filename == CALLASWI]
    if len(matches) != 1 or matches[0].file_size != 5228:
        raise ValueError('Missing, duplicate or changed ' + CALLASWI)
    info = matches[0]
    meta = arc0(info.extra)
    if not meta or meta[0] >> 8 != 0xfffffa:
        raise ValueError('Expected a RISC OS module (FFA) for ' + CALLASWI)
    data = archive.read(info)
    if sha256(data).hexdigest() != CALLASWI_SHA256:
        raise ValueError('Unexpected SHA-256 for ' + CALLASWI)
    print('Verified CallASWI 0.20', CALLASWI_SHA256)
    return data


def inspect_archive(filename, path):
    digest = sha256(path.read_bytes()).hexdigest()
    if filename in ('StrongED.zip', 'StrongED469.zip', 'ZapComplete.zip') and digest != EXPECTED[filename]:
        raise ValueError('Expected the original editor archive for ' + filename)
    with ZipFile(path) as z:
        if len(z.filelist) > 5000 or sum(m.file_size for m in z.filelist) > 48*1024*1024:
            raise ValueError('Archive too large')
        if filename == SYSTEM:
            return read_callaswi(z)
        app = PACKAGES[filename][0].casefold()
        roots = set()
        for f in z.filelist:
            parts = f.filename.replace('\\', '/').split('/')
            if (len(parts) >= 2 and parts[-2].casefold() == app and
                    parts[-1].split(',')[0].casefold() == '!run'):
                roots.add('/'.join(parts[:-1]))
        print(filename, digest, len(z.filelist), 'entries',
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
    for url in ((SYSTEM_URL,) if filename == SYSTEM else PACKAGES[filename][1]):
        print('GET', url)
        try:
            opener = build_opener(SecureRedirect)
            req = Request(url, headers={'User-Agent': 'RiscPC-MiSTer/0.0.47 (ADFS image builder)'})
            with opener.open(req, timeout=30) as resp:
                data = resp.read(LIMIT+1)
            if len(data) > LIMIT or not data.startswith(b'PK'):
                raise ValueError('No ZIP received')
            if filename != SYSTEM and sha256(data).hexdigest() != EXPECTED[filename]:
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
