import json,os,truth as A,truth2 as B
from PIL import Image,ImageDraw,ImageFont,ImageOps
F=ImageFont.truetype('C:/Windows/Fonts/meiryo.ttc',15);FB=ImageFont.truetype('C:/Windows/Fonts/meiryob.ttc',18)
P=[('現行 4B 4ビット','q3vl4b-now'),('Qwen3-VL-4B 8ビット','q3vl4b-q8'),('Qwen3.5-9B 4ビット','q35-9b-q4'),('Qwen3.6-35B 4ビット','q36-35b'),('Gemma4 12B 4ビット','g4-12b-%simg'),('Gemma4 26B 4ビット','g4-26b-%simg')]
def tag(t,h):
    if '%s' in t:return t.replace('%simg','s-img') if not h else t.replace('%simg','img-H')
    return t+('-H' if h else '-s')
J={'legs':'脚の数','leg_shape':'脚の形','category':'種類','drawers':'引出','doors':'扉','open_compartments':'棚','seat_cushions':'座','back_cushions':'背クッション','armrests':'肘','top_outline':'天板','headboard':'頭板','closed_fronts':'引出+扉'}
V={'front':'正面','back':'背面','end':'側面','angled':'斜め','not_whole':'見切れ',None:'—'}
def fmt(x):return {'True':'有','False':'無','tapered_round':'先細り丸','tapered_square':'先細り角','straight_square':'角','round':'丸','turned':'挽物','metal_bar':'金属','panel':'板','none':'なし','cabinet':'収納','table':'机','desk':'机','chair':'椅子','sofa_or_bench':'ソファ','bed':'ベッド','rectangle':'四角','rectangle_rounded_corners':'角丸','cut_corners':'角切','half_round':'半円','oval_or_capsule':'長円','not_applicable':'なし'}.get(str(x),str(x))
def row(j,G,n):
    a=j['answers'];c=t=0;w=[]
    i,d=G.STRUCT.get(n,(0,{}));x=a['struct'].get(n,{})
    for k,v in d.items():
        g=(x.get('drawers',-9)+x.get('doors',-9)) if k=='closed_fronts' else x.get(k);t+=1
        if g in v:c+=1
        else:w.append(f'{J[k]} {fmt(g)}(正{fmt(v[0])})')
    W={}
    for i,v in G.VIEW.get(n,{}).items():
        g=a['view'][f'{n}{i}'];t+=1
        if g in v:c+=1
        else:W[f'{V[v[0]]}→{V.get(g,g)}']=W.get(f'{V[v[0]]}→{V.get(g,g)}',0)+1
    for q,m in W.items():w.append(q+(f'×{m}' if m>1 else ''))
    e=0
    for (m,i,k,v),z in zip(G.PAIR,a['pair']):
        if m==n:
            t+=1
            if z[3] is v:c+=1
            else:e+=1
    if e:w.append(f'同色判定×{e}')
    for z in a['box']:
        if z[0]==n:
            t+=1
            if z[3]>=.7:c+=1
            else:w.append('枠のずれ')
    nq=1+len(G.VIEW.get(n,{}))+sum(p[0]==n for p in G.PAIR)+sum(b[0]==n for b in a['box'])
    return c,t,w,nq
def photo(G,cat,n,i):
    f=f'C:/Users/oh12k/Desktop/IMG_{3600+i}.jpeg' if n=='dining' else cat[G.KEY.get(n,n)]['photos'][i][1]
    return ImageOps.exif_transpose(Image.open(f)).convert('RGB') if os.path.exists(f) else None
def sheet(out,G,cat,L,h):
    D=[json.load(open(f'result-{tag(t,h)}.json',encoding='utf-8')) for _,t in P];CW=300;TW=230;RH=180
    s=Image.new('RGB',(TW+CW*6,60+RH*len(L)),'white');d=ImageDraw.Draw(s)
    for k,(n,_) in enumerate(P):
        d.text((TW+CW*k+6,4),n,(0,0,0),font=FB);d.text((TW+CW*k+6,32),f'1問 {D[k]["secPerQuestion"]}秒  空きメモリ最小 {D[k]["minFreeRamGB"]}GB',(80,80,80),font=F)
    for r,n in enumerate(L):
        y=60+RH*r;d.line((0,y,s.width,y),(200,200,200));im=photo(G,cat,n,G.STRUCT[n][0])
        if im is not None:im.thumbnail((TW-10,RH-28));s.paste(im,(4,y+4))
        nm='手持ちテーブル' if n=='dining' else cat[G.KEY.get(n,n)]['name'].replace('\n',' ');d.text((4,y+RH-22 if im is not None else y+60),nm[:19 if im is not None else 20],(0,0,0),font=F);d.text((4,y+84),'' if im is not None else '（写真は削除済み）',(150,0,0),font=F)
        for k in range(6):
            c,t,w,nq=row(D[k],G,n);q=c/t;col=(225,245,225) if q>=.9 else (255,250,220) if q>=.75 else (255,228,225);x=TW+CW*k;d.rectangle((x+1,y+1,x+CW-2,y+RH-1),fill=col);d.text((x+6,y+3),f'{c}/{t} 正解　{nq}問で約{D[k]["secPerQuestion"]*nq:.0f}秒',(0,0,0),font=FB)
            for m,z in enumerate(w[:6]):d.text((x+6,y+30+m*24),('✕ '+z+(f' ほか{len(w)-6}件' if m==5 and len(w)>6 else ''))[:24],(150,0,0),font=F)
    s.save(out)
ca=json.load(open('catalog.json',encoding='utf-8'));cb=json.load(open('catalog2.json',encoding='utf-8'));l=list(A.STRUCT);m=list(B.STRUCT)
sheet('gen/read-1.png',A,ca,l[:8],0);sheet('gen/read-2.png',A,ca,l[8:],0);sheet('gen/read-3.png',B,cb,m[:8],1);sheet('gen/read-4.png',B,cb,m[8:16],1);sheet('gen/read-5.png',B,cb,m[16:],1)
for f in sorted(os.listdir('.')):
    if f.startswith('result-'):
        j=json.load(open(f,encoding='utf-8'));print(j['tag'],j['total'],j['score'],j['secPerQuestion'],j['load'],j['peakVramMiB'],j['minFreeRamGB'])
