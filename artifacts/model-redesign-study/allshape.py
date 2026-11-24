import sys,os,json;sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import torch
from PIL import Image,ImageDraw,ImageFont
from render3d import splat,load
F=ImageFont.truetype('C:/Windows/Fonts/meiryo.ttc',20);F2=ImageFont.truetype('C:/Windows/Fonts/meiryob.ttc',22)
R={}
for d in ('t512','t1024'):
    for h in ('','h'):
        for x in json.load(open(f'gen/{d}{h}/rec.json')):R[d,x['product']]=(x['seconds'],max(v[1] for v in x['steps'].values()),x['faces'])
for f in ('p1024/rec-a','p1024b/rec','p1024h/rec'):
    for x in json.load(open(f'gen/{f}.json')):R['p1024',x['product']]=(x['seconds'],max(v[1] for v in x['steps'].values()),x['faces'])
R['p1024','usm']=(224.1,9.4,34372670)
for l in '''psf 49.5 417190
flymee 47.5 375656
tron 48.0 406960
kaino 45.7 319036
kruki 48.1 404460
dining 45.6 319248'''.splitlines()+[' '.join(x.split()[i] for i in (0,1,5)) for x in open('hun2.log') if ' GB ' in x]:
    a=l.split();R['hun',a[0]]=(float(a[1]),5.5,int(a[2]))
NAME=dict(psf='PSFソファ',flymee='FLYMEeベンチソファ',tron='TRONソファ',kaino='KAINOチェア',adday='ADDAYベッド',kruki='KRUKIチェア',fumi='Fumiソファ',playa='PLAYAソファ',lunam='LUNAMチェア',porto='Portoテーブル',sala='SALA収納',dining='手持ちテーブル',coccole='coccoleテーブル',demi='DEMI TV台',usm='USM収納',**{'109227':'Blinkチェア','107895':'CANTALOUPEチェア','119279':'GISELAベッド'})
SRC={}
for f,L in (('soft1',['psf','flymee','tron','kaino','adday','kruki']),('soft2',['fumi','playa','lunam','109227','107895','119279']),('rigid',['porto','sala','dining','coccole','demi'])):
    for k,n in enumerate(L):SRC[n]=(Image.open(f'gen/{f}.png').convert('RGB'),k)
HUN=['psf','flymee','tron','kaino','kruki','dining'];hi=Image.open('gen/hun.png').convert('RGB');U=300
def cells(n):
    o=[]
    if n in SRC:
        im,k=SRC[n];o=[im.crop((330*j,30+330*k,330*j+330,360+330*k)) for j in range(7)]
    else:
        a=Image.open(f'gen/t512/{n}-input.png').convert('RGB');o=[a]+[Image.open(f'gen/{t}/{n}.png').convert('RGB').crop((400*j,0,400*j+400,400)) for t in ('t512','t1024') for j in (2,3)]+[None,None]
    if n in HUN:k=HUN.index(n);h=[hi.crop((360*j,34+360*k,360*j+360,394+360*k)) for j in (1,2)]
    elif os.path.exists(f'gen/hun/{n}.npz'):
        v,nn,_=load(f'gen/hun/{n}.npz');h=[splat(v,nn,None,a,e,S=700,out=360) for a,e in ((35,15),(215,15))];del v,nn;torch.cuda.empty_cache()
    else:h=[None,None]
    return [o[0]]+h+o[1:]
for name,P in (('1ソファ',['psf','flymee','tron','fumi','playa']),('2椅子とベッド',['kaino','kruki','lunam','109227','107895','adday','119279']),('3箱もの',['porto','dining','coccole','sala','usm','demi'])):
    s=Image.new('RGB',(9*U,50+(U+64)*len(P)),'white');d=ImageDraw.Draw(s)
    for j,x in ((0,'写真'),(1,'今の方式 Hunyuan3D'),(3,'TRELLIS.2 512'),(5,'TRELLIS.2 1024'),(7,'Pixal3D 1024')):d.text((j*U+8,10),x,(0,0,0),font=F2)
    for k,n in enumerate(P):
        y=50+(U+64)*k;d.text((8,y+U+4),NAME[n],(0,0,0),font=F)
        for j,x in enumerate(cells(n)):
            if x is not None:s.paste(x.resize((U,U),Image.LANCZOS),(U*j,y))
            else:
                if j in(1,3,5,7):d.text((U*j+20,y+U//2),'測っていない' if j==1 else '画像なし（モデルを削除済み）',(150,0,0),font=F)
        for j,t in ((1,'hun'),(3,'t512'),(5,'t1024'),(7,'p1024')):
            if (t,n) in R:
                a,b,c=R[t,n];w=' ※他の処理と重なり、参考値' if t=='p1024' and n in('dining','107895') else '';d.text((U*j+8,y+U+4),f'{a:.0f}秒  VRAM {b}GB  {c/1e4:,.0f}万面'+w,(0,0,0),font=F)
        d.line((0,y+U+50,9*U,y+U+50),(200,200,200))
        for j in (1,3,5,7):d.line((U*j,y,U*j,y+U+50),(220,220,220))
    s.save(f'gen/all-{name}.png')
import statistics as S
for t in ('hun','t512','t1024','p1024'):
    v=[a[0] for (q,n),a in R.items() if q==t and not(t=='p1024' and n in('dining','107895'))];print(t,len(v),round(S.median(v)),round(S.mean(v)),min(v),max(v))
