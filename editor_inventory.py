"""List compatibility information, without executing any downloaded content."""
from pathlib import Path
import tempfile,re,concurrent.futures
from urllib.request import build_opener,Request
from zipfile import ZipFile
from archives import acquire, SecureRedirect, arc0
from adfs import Image
from bootdisc import install
with tempfile.TemporaryDirectory() as d:
    p=Path(d)
    f,_=acquire('StrongED.zip',p)
    with ZipFile(f) as z:
        for i in z.infolist():
            if 'GetClib' in i.filename or i.filename in ('StrongED/!StrongED/StartUp/ConfigDir','StrongED/!StrongED/StartUp/OSversion'):
                print('HELPER',ascii(i.filename),i.file_size,arc0(i.extra))
                if 'StartUp' in i.filename:
                    for l in z.read(i).splitlines():
                        if l and not l.startswith(b'|'):print('DEPEND',ascii(l)[:185])
            if i.filename.startswith('StrongED/!StrongED/') and b'GetClibInfo' in z.read(i):
                print('USES',ascii(i.filename))
    original=Image.write
    def check(self,path):
        entries=original(self,path)
        for k,(load,exc,flags,b) in entries.items():
            if k.lower().endswith('/startup/appvars'):
                print('APPVARS',k,hex(load),hex(flags),len(b))
        print('FILECOUNT',len([k for k in entries if k.lower().startswith('editor47/')]))
        return entries
    Image.write=check
    install(p/'Check.hdf',p,True,True)
def visit(url):
    try:
        with build_opener(SecureRedirect).open(Request(url,headers={'User-Agent':'RiscPC-MiSTer/0.0.47 (software catalog)'}),timeout=10) as r:
            page=r.read(3800000)
            info=['CAT %s %s %d'%(url,r.geturl(),len(page))]
            for m in re.findall(rb'href\s*=\s*["\x27]([^"\x27]{1,250})|(?:Package|Filename): ([^\r\n]{1,250})',page,re.I):
                s=b''.join(m)
                if re.search(rb'zap|editor|harddisc|discimage|extrapack',s,re.I) or 'zap' in url.lower() or 'Z/' in url:
                    info.append('LINK '+ascii(s))
            print('\n'.join(info[:48]))
    except Exception as e: print('CAT',url,str(e)[:135])
with concurrent.futures.ThreadPoolExecutor(4) as pool:
    list(pool.map(visit, ['https://www.arcarc.nl/archive/Apps/Z/Zap%20(FR)/','https://www.arcarc.nl/archive/Apps/Z/','https://www.zap.uk.eu.org/','https://www.riscosopen.org/content/downloads/common','https://www.riscosopen.org/content/downloads/other','https://packages.riscosopen.org/packages/pkg/rool','https://www.riscos.info/packages/','https://www.riscos.fr/','https://www.riscos.fr/editeurs.html','https://www.riscos.com/ftp_space/','http://zap.tartarus.org/','http://arcarc.nl/archive/Apps/Z/Zap%20(FR)/']))
