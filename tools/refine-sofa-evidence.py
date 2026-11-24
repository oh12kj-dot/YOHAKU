"""Discriminating crop/closeup checks; never assumes a proposed feature is present."""
from pathlib import Path
import sys,json,time,hashlib
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'apps/ue/Tools'))
from PIL import Image,ImageOps,ImageDraw
from quantized_photo import Analyzer,schema
from reconstruction_recipe import atomic_json

if __name__=='__main__':
 source,analysis,out,profile_path=map(Path,sys.argv[1:5]);out.mkdir(exist_ok=False)
 profile=json.loads(profile_path.read_text(encoding='utf-8-sig'))
 photos=[p for p in json.loads((source/'photo-selection.json').read_text(encoding='utf-8'))['photos'] if p.get('file')]
 reference=json.loads((analysis/'execution.json').read_text(encoding='utf-8'))['reference']
 primary=next(p for p in photos if p['id']==reference);im=ImageOps.exif_transpose(Image.open(source/primary['file'])).convert('RGB')
 parts=json.loads((analysis/'parts.json').read_text(encoding='utf-8'))
 box=dict(type='array',minItems=4,maxItems=4,items=dict(type='integer',minimum=0,maximum=1000))
 confirmation=schema(dict(present=dict(type='boolean'),box=box))
 detail=schema(dict(isCloseup=dict(type='boolean'),electricalPlate=dict(type='boolean'),materialOnly=dict(type='boolean'),sameFinish=dict(type='boolean')))
 port=schema(dict(plateBox=box,socketCount=dict(type='integer',minimum=0,maximum=8),usbCount=dict(type='integer',minimum=0,maximum=8)))
 results=[];aux=[];start=time.perf_counter()
 with Analyzer(dict(profile,photoAnalysisParallel=1,photoAnalysisImageEdge=1024),out,image_tokens=1024) as a:
  for r in parts:
   b=r['discovery']['box'];w,h=im.size;b=[round(v*(w if k%2==0 else h)/1000) for k,v in enumerate(b)]
   cx,cy=(b[0]+b[2])/2,(b[1]+b[3])/2;side=max(b[2]-b[0],b[3]-b[1])*1.5
   cropbox=[max(0,round(cx-side/2)),max(0,round(cy-side/2)),min(w,round(cx+side/2)),min(h,round(cy+side/2))]
   crop=im.crop(cropbox);crop.save(out/(r['id']+'.png'))
   prompt=f'Find the {r["discovery"]["label"]} in this image. Is this exact physical part visible? Return present and its bounding box in THIS IMAGE coordinates 0..1000. A black electrical plate may have tiny sockets not resolved; do not require readable text. For legs require an actual narrow support below furniture.'
   result=a.ask([crop],prompt,confirmation,max_tokens=180)
   cb=result['box'];cw,ch=crop.size;actual=[cropbox[k%2]+round(cb[k]*(cw if k%2==0 else ch)/1000) for k in range(4)]
   results.append(dict(id=r['id'],sourceId=primary['id'],role=r['discovery']['role'],kind=r['discovery']['kind'],roiPixels=actual,cropPixels=cropbox,discoveryPixels=b,result=result))
   atomic_json(out/'parts.json',results);print(r['id'],result,flush=True)
  # Whole-page finish checks from previous pass are retained. Reclassify high-detail
  # photographs without forcing a mutually exclusive category label.
  previous=json.loads((analysis/'auxiliary.json').read_text(encoding='utf-8'))
  for row in previous:
   if row['result']['purpose']=='whole':continue
   ph=next(p for p in photos if p['id']==row['id'])
   image=ImageOps.exif_transpose(Image.open(source/ph['file'])).convert('RGB')
   v=a.ask([im,image], 'Reference is the brown sofa. Inspect CANDIDATE. isCloseup=true if it shows a small part rather than whole sofa. electricalPlate=true only if a real electrical outlet or USB plate is clearly shown. materialOnly=true if a clear upholstery patch without outlet or major object edges can be sampled. sameFinish compares upholstery with reference: grey/blue is false. Answer four booleans.',detail,max_tokens=180)
   entry=dict(id=row['id'],file=ph['file'],sha256=ph['sha256'],pixels=list(image.size),result=v)
   if v['electricalPlate'] and v['sameFinish']:
    entry['port']=a.ask([image], 'Locate the black electrical outlet plate. Give its tight bounding box 0..1000. Count AC outlet groups as socketCount and USB connector openings as usbCount. Do not count screws or printed labels as connectors.',port,max_tokens=240)
   aux.append(entry);atomic_json(out/'auxiliary.json',aux);print(row['id'][:8],v,flush=True)
 atomic_json(out/'execution.json',dict(seconds=time.perf_counter()-start,analyzer=a.evidence))
