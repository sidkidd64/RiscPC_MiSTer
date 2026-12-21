"""Check 3.70 directory capacity, module and font installation dependencies."""
import re, io, struct, tempfile, collections
from pathlib import Path
from hashlib import sha256
from urllib.request import build_opener,Request
from zipfile import ZipFile
from archives import acquire, SecureRedirect, SYSTEM, arc0
from adfs import Image,encoded
url='https://www.tankstage.co.uk/Software/ZapComplete.zip'
with build_opener(SecureRedirect).open(Request(url,headers={'User-Agent':'RiscPC-MiSTer/0.0.47 (software catalog)'}),timeout=23) as r:
    page=r.read(8000000)
assert sha256(page).hexdigest()=='6d5d572f1686cf532b3147136382f0d84814afcf7dcb30099cb88197a9965ed3'
cats=collections.defaultdict(set)
with ZipFile(io.BytesIO(page)) as z:
    for i in z.filelist:
        parts=i.filename.strip('/').split('/')
        for j,c in enumerate(parts):
            cats['/'.join(parts[:j])].add(c)
        try:
            for c in parts:encoded(c)
        except Exception as e: print('BAD',ascii(i.filename),str(e)[:90])
        if i.filename in ['!ReadMe','!Zap/Code/Config/RunScript','!Boot/Choices/!ZapUser/!Run','!Boot/Resources/!ZapFonts/!Boot']:
            for l in z.read(i).splitlines():
                if re.search(rb'requir|risc os|riscpc|arm|zapredraw|install|old|compatib|3\.7|system|file |font|callaswi|1\.48|1\.47',l,re.I):print('REQ',ascii(l)[:134])
        if i.filename.endswith(('/ZapRedraw','/Code/Zap','/ObeySpt','/AddPath','/SetZapGen','/RunScript','/ConfigScan','/CreateConf')):
            b=z.read(i)
            meta=arc0(i.extra)
            off=struct.unpack_from('<I',b,20)[0] if meta[0]>>8==0xfffffa else 0
            print('FILE',ascii(i.filename),len(b),hex(meta[0]),ascii(b[off:off+50].split(b'\0')[0]) if off else '')
    for k,v in sorted(cats.items()):
        if k.count('/')<2 or k in ['!Boot/Choices/!ZapUser','!Boot/Resources/!ZapFonts','!Zap/Code/Tools'] or len(v)>58:
            print('DIR',ascii(k),len(v),ascii(sorted(v))[:330])
    tools=b'1KillDAreas'
    print('USES', [i.filename for i in z.filelist if tools.lower() in z.read(i).lower()])
with tempfile.TemporaryDirectory() as d:
    p=Path(d)
    f,root=acquire('StrongED469.zip',p)
    with ZipFile(f) as z:
        for i in z.filelist:
            if i.filename.startswith(root+'/Tools/') and len(i.filename.split('/'))==3:
                print('TOOL',ascii(i.filename),hex(arc0(i.extra)[0]),i.file_size)
