"""Runs the generation stages on the local test photos (local-models/test-photos): cut-out, shape, camera fit.
generation-study.py OUT [product substring ...]   writes OUT/<product>/ raw.npz, shape.npz, cut.png and OUT/summary.json"""
from pathlib import Path
import sys,json,time,os
ROOT=Path(__file__).resolve().parents[1];TOOLS=ROOT/'apps/ue/Tools'
sys.path.insert(0,str(TOOLS));sys.path.append(str(ROOT/'local-runtime/triposr_packages'));sys.path.append(str(ROOT/'local-runtime/python_packages'))
PHOTOS=ROOT/'local-models/test-photos';DESK=Path.home()/'Desktop'
# Photo index used as the shape input (same as the model study; judged to be the clearest whole view).
MAIN=dict(greeniche=3,sala=7,KAINO=1,DEMI=1,dining=2,kruki=14,hilma=6)
def profile():
    p=json.loads((Path(os.environ['LOCALAPPDATA'])/'Yohaku/LocalGeneration/runtime.json').read_text(encoding='utf-8'))
    p.update(localModels=str(ROOT/'local-models'),_cacheRoot=str(ROOT/'local-models/test-photos/.cache'));return p
def products():
    d=json.loads((PHOTOS/'catalog.json').read_text(encoding='utf-8'));out={}
    for key,row in d.items():
        if key=='greeniche original furnitu':continue          # same product as 'greeniche'
        short=key.split('(')[0].split(' ')[0] if key[0].isupper() else key
        short=dict(InRoom='MERAKI').get(short,short)
        out[short]=dict(name=row['name'],photos=[PHOTOS/p[1] for p in row['photos']],row=row)
    out['dining']=dict(name='dining table',photos=[DESK/f'IMG_{3600+i}.jpeg' for i in range(5)],row=dict(dimensions=dict(widthMm=800,depthMm=600,heightMm=600)))
    return out
def load(path,edge=2048):
    from PIL import Image,ImageOps
    im=ImageOps.exif_transpose(Image.open(path)).convert('RGB');im.thumbnail((edge,edge));return im
if __name__=='__main__':
    import numpy as np
    attempt=int(os.environ.get('ATTEMPT','0'));out=Path(sys.argv[1]).resolve();want=sys.argv[2:];out.mkdir(parents=True,exist_ok=True)
    import segmentation,shape_generation as SG
    prof=profile();summary=json.loads((out/'summary.json').read_text(encoding='utf-8')) if (out/'summary.json').exists() else {}
    for key,row in products().items():
        if want and not any(w.lower() in key.lower() for w in want):continue
        folder=out/key;folder.mkdir(exist_ok=True);image=load(row['photos'][MAIN.get(key,0)]);t={};began=time.time()
        box=None
        if key=='dining':w,h=image.size;box=[.1*w,.023*h,.943*w,.933*h]
        rgba=SG._log(t,'cutout',lambda:segmentation.remove(image,prof,box));rgba.save(folder/'cut.png');segmentation.release()
        v,f=SG.trellis(rgba,prof,timings=t,attempt=attempt);rv,rf,report=SG.rebuild(v,f,t);total=time.time()-began
        a,b=SG.to_editor(rv,rf);np.savez(folder/'raw.npz',v=v.numpy(),f=f.numpy().astype(np.int32));np.savez(folder/'shape.npz',v=a,f=b)
        summary[key]=dict(seconds=round(total,1),timings=t,rawFaces=len(f),size=np.ptp(a,axis=0).round(4).tolist(),**report)
        (out/'summary.json').write_text(json.dumps(summary,ensure_ascii=False,indent=1),encoding='utf-8');print(key,json.dumps(summary[key]),flush=True)
