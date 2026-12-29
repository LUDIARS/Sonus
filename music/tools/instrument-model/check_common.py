from common import *
import struct,subprocess,tempfile
CLI=os.environ['SONUS_SCORE']                  # the built sonus-score
T=tempfile.mkdtemp()
def midi(path,program,key,seconds=3.0,velocity=100):   # one note at 120 BPM
    t=int(seconds*960); vl=lambda v:bytes(([128|v>>7] if v>127 else [])+[v&127])
    e=bytes([0,0xC0,program,0,0x90,key,velocity])+vl(t)+bytes([0x80,key,0,0,0xFF,0x2F,0])
    open(path,'wb').write(b'MThd'+struct.pack('>IHHH',6,0,1,480)+b'MTrk'+struct.pack('>I',len(e))+e)
def render(seconds):
    subprocess.run(f'{CLI} build {T}/k.mid {T}/k.score --room dry --once >/dev/null && {CLI} render {T}/k.score {T}/k.wav --seconds {seconds} >/dev/null',shell=True,check=True)
