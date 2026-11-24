import sys,os;sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import sys,os,time
import torch,numpy as np
from PIL import Image,ImageDraw,ImageFont
from render3d import splat,load
F=ImageFont.truetype('C:/Windows/Fonts/meiryo.ttc',18)
P=sys.argv[2:];rows=[]
for n in P:
    h='h' if n in('kruki','fumi','playa','lunam','109227','107895','119279') else ''
    T=[Image.open(f'gen/t512{h}/{n}-input.png').resize((330,330))]
    for t,yaw in ((f't512{h}',0),(f't1024{h}',0),('p1024h' if h else ('p1024b' if n in('dining','coccole','demi') else 'p1024'),0)):
        f=f'gen/{t}/{n}.npz'
        if not os.path.exists(f) or os.path.getsize(f)>7e8:T+=[Image.new('RGB',(330,330),'gray')]*2;continue
        try:
            v,nn,_=load(f)
            for a,e in ((35,15),(215,15)):T.append(splat(v,nn,None,a,e,S=990,out=330))
            del v,nn;torch.cuda.empty_cache()
        except Exception as x:print(n,t,repr(x)[:80]);torch.cuda.empty_cache();T+=[Image.new('RGB',(330,330),'gray')]*(2-(len(T)-1)%2)
    rows.append(T)
s=Image.new('RGB',(330*7,30+330*len(P)),'white');d=ImageDraw.Draw(s)
for j,x in enumerate(['写真','TRELLIS.2 512','','TRELLIS.2 1024','','Pixal3D 1024','']):d.text((330*j+8,3),x,(0,0,0),font=F)
for k,T in enumerate(rows):
    for j,x in enumerate(T):s.paste(x,(330*j,30+330*k))
s.save(sys.argv[1])
