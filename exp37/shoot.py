import concurrent.futures,pathlib,subprocess,sys
sys.path.insert(0,'scripts')
from capture_screenshots import bmp24_to_png
shots=[l.split() for l in open(sys.argv[1]) if l.strip() and not l.startswith('#')]
out=pathlib.Path(sys.argv[2]); out.mkdir(parents=True,exist_ok=True)
game='build/determinism/apps/islwe_game/islwe_game'
def one(s):
    name,seed,cx,cy,cz,dx,dz,yaw,pitch=s[:9]
    if seed[0]=='t': seed='0x'+int(seed[1:]).to_bytes(8,'little').hex()+'0'*16  # As seed128_from_u64(seed, 0) in tests
    bmp=out/(name+'.bmp')
    cmd=[game,'--play','--offscreen','--width','1280','--height','720','--seed',seed,'--cx',cx,'--cy',cy,'--cz',cz,
         '--dx',dx,'--dz',dz,'--yaw-deg',yaw,'--pitch-deg',pitch,'--frames','6','--capture-time','2.5','--screenshot',str(bmp)]+s[9:]
    r=subprocess.run(cmd,capture_output=True,text=True,timeout=600)
    (out/(name+'.log')).write_text(r.stdout[-6000:]+r.stderr[-3000:])
    if bmp.exists():
        bmp24_to_png(bmp,out/(name+'.png')); bmp.unlink()
    return name,r.returncode
bad=0
with concurrent.futures.ThreadPoolExecutor(2) as ex:
    for n,rc in ex.map(one,shots):
        print(n,rc,flush=True); bad+=rc!=0
sys.exit(bad>0)
