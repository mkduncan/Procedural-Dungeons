import concurrent.futures,os,pathlib,subprocess,sys
sys.path.insert(0,'scripts')
from capture_screenshots import bmp24_to_png
shots=[l.split() for l in open(sys.argv[1]) if l.strip() and not l.startswith('#')]
out=pathlib.Path(sys.argv[2]); out.mkdir(parents=True,exist_ok=True)
game='build/determinism/apps/islwe_game/islwe_game'
def one(s):
    name,seed,cx,cy,cz,dx,dz,yaw,pitch,frames=s[:10]
    env=dict(os.environ); env.update(x.split('=',1) for x in s[10:] if '=' in x and not x.startswith('--'))
    if seed[0]=='t': seed='0x'+int(seed[1:]).to_bytes(8,'little').hex()+'0'*16
    bmp=out/(name+'.bmp')
    cmd=[game,'--play','--offscreen','--width','1280','--height','720','--seed',seed,'--cx',cx,'--cy',cy,'--cz',cz]
    if dx!='-': cmd+=['--dx',dx,'--dz',dz]
    cmd+=['--yaw-deg',yaw,'--pitch-deg',pitch,'--frames',frames,'--screenshot',str(bmp)]
    r=subprocess.run(cmd,capture_output=True,text=True,timeout=1500,env=env)
    (out/(name+'.log')).write_text(r.stdout[-9000:]+r.stderr[-3000:])
    for b in out.glob(name+'.bmp*'):
        bmp24_to_png(b,out/(b.name.replace('.bmp','')+'.png')); b.unlink()
    return name,r.returncode
bad=0
with concurrent.futures.ThreadPoolExecutor(2) as ex:
    for n,rc in ex.map(one,shots):
        print(n,rc,flush=True); bad+=rc!=0
sys.exit(bad>0)
