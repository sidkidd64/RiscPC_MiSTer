"""List archive structure and loader dependencies without running third-party code."""
import re
import tempfile
from pathlib import Path
from zipfile import ZipFile
from urllib.request import build_opener,Request
from archives import acquire, SecureRedirect, arc0
with tempfile.TemporaryDirectory() as d:
    for name in ['StrongED.zip','StrongED469.zip']:
        path, root = acquire(name,Path(d))
        with ZipFile(path) as a:
            for info in a.infolist():
                n = info.filename.lower()
                if ('startup' in n or 'appvar' in n or n.endswith(('!stronged/!run','!stronged/!boot','/heapsort32','/callaswi'))):
                    print('ENTRY',ascii(info.filename),info.file_size,arc0(info.extra))
                    if n.endswith(('!stronged/!run','!stronged/!boot','/appvars')):
                        for line in a.read(info).splitlines():
                            if re.search(rb'appvars|startup|callaswi|heapsort|obey\$dir|stronged\$dir|stronged\$path|rmensure|utilitymodule',line,re.I):
                                print('DEP',ascii(line)[:235])
for url in ['https://arcarc.nl/archive/Apps/Z/Zap%20(FR)/','https://arcarc.nl/archive/Apps/Z/','https://zap.tartarus.org/','https://packages.riscosopen.org/packages/pkg/thirdparty','https://www.riscos.info/packages/pkg/arm/Packages']:
    try:
        with build_opener(SecureRedirect).open(Request(url,headers={'User-Agent':'RiscPC-MiSTer/0.0.47 (software catalog)'}),timeout=10) as r:
            page=r.read(3500000)
            print('CAT',url,r.geturl(),len(page))
            for m in re.findall(rb'href\s*=\s*["\x27]([^"\x27]{1,250})|(?:Package|Filename): ([^\r\n]{1,250})',page,re.I):
                s=b''.join(m)
                if b'zap' in s.lower() or b'(FR)' in url.encode() or 'tartarus' in url:
                    print('LINK',ascii(s))
    except Exception as e: print('CAT',url,str(e)[:150])
