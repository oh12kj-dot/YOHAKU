"""SAM 3.1: whole product by box or by word, and parts by word (tabletop, leg, drawer, ...)."""
import sys,os,json,time,colorsys
W=os.path.dirname(os.path.abspath(__file__));C='C:/AI/ComfyUI_windows_portable/ComfyUI';sys.path[:0]=[C,W];argv=sys.argv;sys.argv=[argv[0]];os.chdir(C)
import torch,numpy as np
from PIL import Image,ImageOps,ImageDraw,ImageFont
import truth as G,comfy.sd,comfy.model_management as MM,nodes,comfy_extras.nodes_sam3 as S3
cat=json.load(open(W+'/catalog.json',encoding='utf-8'));F=ImageFont.truetype('C:/Windows/Fonts/meiryo.ttc',15)
def photo(n,i,e=1280):
    f=f'C:/Users/oh12k/Desktop/IMG_{3600+i}.jpeg' if n=='dining' else cat[G.KEY.get(n,n)]['photos'][i][1]
    im=ImageOps.exif_transpose(Image.open(f)).convert('RGB');im.thumbnail((e,e));return im
ten=lambda im:torch.from_numpy(np.asarray(im,np.float32)/255)[None]
WORD=dict(porto='table',coccole='table',greeniche='tv board',nora='cabinet',psf='sofa',sala='sideboard',usm='cabinet',flymee='blue sofa',tron='sofa',fika='table',kaino='chair',meraki='desk',demi='tv stand',adday='bed',dining='wooden table')
TH=float(os.environ.get('TH','.5'))
PARTS=['table top','leg','drawer','cabinet door','drawer handle','seat cushion','back cushion','armrest','open shelf compartment']
with torch.inference_mode():
    t=time.time();M,clip,_,_=comfy.sd.load_checkpoint_guess_config(C+'/models/checkpoints/sam3.1_multiplex_fp16.safetensors',output_vae=False,output_clip=True);print('load',round(time.time()-t,1))
    enc=lambda s:nodes.CLIPTextEncode().encode(clip,s)[0]
    def run(im,**k):
        torch.cuda.synchronize();torch.cuda.reset_peak_memory_stats();t=time.time();o=S3.SAM3_Detect.execute(M,ten(im),individual_masks=True,**k).args;torch.cuda.synchronize()
        m=o[0].float().cpu().numpy();return (m if m.ndim==3 else m[None]),o[1],time.time()-t,torch.cuda.max_memory_allocated()/1e9
    if 'whole' in argv[1:]:
        tiles=[]
        for (n,i),g in G.BOX.items():
            im=photo(n,i);w,h=im.size;b=np.array(g)/1000*[w,h,w,h];a=run(im,bboxes=dict(x=b[0],y=b[1],width=b[2]-b[0],height=b[3]-b[1]));c=run(im,conditioning=enc(WORD[n]));mb=a[0][0]>.5
            best=max(((np.sum(mb&(x>.5))/max(1,np.sum(mb|(x>.5))),x) for x in c[0]),key=lambda z:z[0],default=(0,None)) if len(c[0]) else (0,None)
            print(n,i,'box sec',round(a[2],2),'text sec',round(c[2],2),'VRAM',round(max(a[3],c[3]),1),'objects found',len(c[0]),'agreement of the two masks',round(float(best[0]),2),flush=True)
            T=[im]
            for m in (mb,best[1]):
                k=np.asarray(im,float).copy()
                if m is not None:k[~(m>.5)]=k[~(m>.5)]*.2+[180,0,180]
                else:k*=.2
                T.append(Image.fromarray(np.uint8(np.clip(k,0,255))))
            tiles.append((f'{n}{i}',T))
        s=Image.new('RGB',(1800,8*235),'white');d=ImageDraw.Draw(s)
        for k,(n,T) in enumerate(tiles):
            for j,x in enumerate(T):x=x.copy();x.thumbnail((296,215));s.paste(x,((k%2)*900+j*300,(k//2)*235+18))
            d.text(((k%2)*900+4,(k//2)*235+2),n+'  photo | SAM box | SAM word',(0,0,0))
        s.save(W+'/sam-whole.png')
    if 'parts' in argv[1:]:
        s=Image.new('RGB',(5*420,3*400),'white');d=ImageDraw.Draw(s);out={};C9=[enc(p+':12') for p in PARTS];t0=time.time()
        for k,(n,(i,a)) in enumerate(G.STRUCT.items()):
            im=photo(n,i);v=np.asarray(im,float).copy();cnt={}
            for p,cc in zip(PARTS,C9):
                m,bx,sec,vr=run(im,conditioning=cc,threshold=TH);keep=[]
                area=im.width*im.height
                for x in m:
                    x=x>.5
                    if x.sum()<area*2e-4 or any(np.sum(x&y)/max(1,min(x.sum(),y.sum()))>.7 for y in keep):continue
                    keep.append(x)
                cnt[p]=len(keep)
                for x in keep:
                    col=np.array(colorsys.hsv_to_rgb((PARTS.index(p)/9+.03*keep.index(x) if False else PARTS.index(p)/9),.9,1))*255;v[x]=v[x]*.6+col*.4
            out[n]=cnt;print(n,{p:c for p,c in cnt.items() if c},flush=True)
            x=Image.fromarray(np.uint8(np.clip(v,0,255)));x.thumbnail((410,310));s.paste(x,((k%5)*420,(k//5)*400+4));d.text(((k%5)*420+4,(k//5)*400+318),n+' '+', '.join(f'{p}:{c}' for p,c in cnt.items() if c)[:52],(0,0,0),font=F)
        s.save(W+'/sam-parts.png');json.dump(out,open(W+'/sam-parts.json','w'));print('parts sec per photo',round((time.time()-t0)/15,2))
