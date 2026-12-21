"""Build the combined RISC OS 3.70 distribution without redistributing any of its inputs."""
from pathlib import Path
import tempfile,sys
sys.path.insert(0,"setup-test")
from bootdisc import install
from adfs import Image
write=Image.write
def check(self,path):
    entries=write(self,path)
    for k,(load,exc,flags,b) in entries.items():
        if k.lower().endswith(('/startup/appvars','/killdareas','/tools/getclibinf','/!zap/!run','/!zapuser/!run')):
            print('DISK',k,hex(load),hex(flags),len(b))
    for app in ['Test470','Apps/!StrongED','Apps/!Zap']:
        sizes = [len(v[3]) for k,v in entries.items() if k.startswith(app+'/') and v[3]]
        print('PAYLOAD',app,len(sizes),sum(sizes),sum((n+511)//512 for n in sizes))
    return entries
Image.write=check
with tempfile.TemporaryDirectory() as d:
    p=Path(d)
    install(p/'Editors.hdf',p,test=True,editors=True)
