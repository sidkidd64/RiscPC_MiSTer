"""Inspect historical RISC OS editor formats and file type metadata only."""
import re, io, concurrent.futures, tempfile, struct
from hashlib import sha256
from pathlib import Path
from urllib.request import build_opener,Request
from zipfile import ZipFile
from archives import acquire, SecureRedirect, SYSTEM, arc0
def visit(url):
    try:
        with build_opener(SecureRedirect).open(Request(url,headers={'User-Agent':'RiscPC-MiSTer/0.0.47 (software catalog)'}),timeout=14) as r:
            page=r.read(8000000)
            info=['CAT %s %s %d'%(url,r.geturl(),len(page))]
            if page.startswith(b'PK'):
                with ZipFile(io.BytesIO(page)) as z:
                    info.append('ZIP %s %s %d'%(url,sha256(page).hexdigest(),len(z.filelist)))
                    info.append('ROOT '+ascii(sorted(set(x.filename.split('/')[0] for x in z.filelist)))[:380])
                    for i in z.filelist:
                        n=i.filename.lower()
                        if n.endswith(('!zap/!run','!zapuser/!run','!zap/!boot','code/zap','code/obeyspt','code/zapredraw','.zip')) or any(len(p)>10 for p in n.split('/')):
                            info.append('NAME '+ascii(i.filename)+' '+str(i.file_size)+' '+str(arc0(i.extra)))
                            if n.endswith('!zap/!run') and i.file_size<50000:
                                for l in z.read(i).splitlines():
                                    if l and not l.startswith(b'|'):info.append('CMD '+ascii(l)[:184])
            else:
                for s in re.findall(rb'href\s*=\s*["\x27]([^"\x27]{1,250})',page,re.I):
                    if re.search(rb'zap|download|1\.45|stable|\.zip|redraw',s,re.I):info.append('LINK '+ascii(s))
            print('\n'.join(info[:90]))
    except Exception as e: print('CAT',url,str(e)[:135])
with concurrent.futures.ThreadPoolExecutor(4) as pool:
    list(pool.map(visit, ['http://zap.tartarus.org/downloads/stable/','http://zap.tartarus.org/download','https://zap.tartarus.org/ftp/pub/1.45/latest/zap.zip','http://zap.tartarus.org/ftp/pub/1.45/latest/zap.zip','https://www.tankstage.co.uk/Software/','http://arcarc.nl/archive/Apps/Z/Zap%20(FR)/Zap%20%28FR%29%201.45%20%282002%29%28Dominic%20Symes%20et%20al%29.zip','https://www.zap.uk.eu.org/ftp/pub/1.45/latest/zap.zip']))
with tempfile.TemporaryDirectory() as d:
    p=Path(d)
    f,module=acquire(SYSTEM,p)
    help_offset=struct.unpack_from('<I',module,20)[0]
    print('VERSION',ascii(module[help_offset:].split(b'\0')[0])[:100])
    f,root=acquire('StrongED.zip',p)
    with ZipFile(f) as z:
        print('PAYLOAD',sum((i.file_size+511)//512 for i in z.infolist() if i.filename.startswith(root+'/') and '/Modes/' not in i.filename and all(len(p)<=10 for p in i.filename.split('/'))))
        for i in z.filelist:
            if i.filename.startswith(root+'/Tools/') and len(i.filename.split('/'))==4:
                print('TOOL',ascii(i.filename),hex(arc0(i.extra)[0]),i.file_size)
