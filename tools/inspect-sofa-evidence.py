"""Local, recorded whole-image and crop analysis of retained product photographs."""
from pathlib import Path
import sys,json,time,hashlib
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'apps/ue/Tools'))
from PIL import Image,ImageOps,ImageDraw
from quantized_photo import Analyzer,schema
from reconstruction_recipe import atomic_json

def run(source,out,profile):
 out.mkdir(parents=True,exist_ok=False)
 job=json.loads((source/'job.json').read_text(encoding='utf-8-sig'))
 photos=[p for p in json.loads((source/'photo-selection.json').read_text(encoding='utf-8'))['photos'] if p.get('file')]
 reference=next(p for p in photos if p['id']==json.loads((source/'conditioning.json').read_text(encoding='utf-8'))['inputs'][0]['id'])
 box=dict(type='array',minItems=4,maxItems=4,items=dict(type='integer',minimum=0,maximum=1000))
 region=schema(dict(label=dict(type='string'),kind=dict(type='string',enum=['fabric','wood','metal','plastic','glass','other']),role=dict(type='string',enum=['body','cushion','arm','leg','port','seam']),box=box))
 discovery=schema(dict(regions=dict(type='array',minItems=1,maxItems=12,items=region)))
 classification=schema(dict(sameFinish=dict(type='boolean'),purpose=dict(type='string',enum=['whole','material-closeup','port-closeup','other']),clear=dict(type='boolean')))
 verification=schema(dict(present=dict(type='boolean'),kind=dict(type='string',enum=['fabric','wood','metal','plastic','glass','other']),role=dict(type='string',enum=['body','cushion','arm','leg','port','seam']),box=box))
 p=dict(profile,photoAnalysisParallel=1,photoAnalysisImageEdge=1024)
 records=[];t=time.perf_counter()
 with Image.open(source/reference['file']) as f:ref=ImageOps.exif_transpose(f).convert('RGB')
 with Analyzer(p,out,image_tokens=1024) as analyzer:
  prompt=('Inspect this product photograph, not its caption. Locate physically distinct visible furniture parts: individual back cushions, seat cushion, left/right arm, upholstered base, legs, and electrical/USB outlet plate if visible. '
          'Return at most 12 precise bounding boxes in FULL IMAGE coordinates [left,top,right,bottom] 0..1000. Use separate regions even if they share fabric. Do not invent ports from shadows. A port is a localized fitting on the base, not the gap under the seat.')
  parts=analyzer.ask([ref],prompt,discovery,max_tokens=1600)
  atomic_json(out/'discovery.json',parts)
  verified=[];overlay=ref.copy();draw=ImageDraw.Draw(overlay)
  for i,r in enumerate(parts['regions']):
   b=r['box'];w,h=ref.size;x0,y0,x1,y1=[round(v*(w if k%2==0 else h)/1000) for k,v in enumerate(b)]
   if x1<=x0 or y1<=y0:continue
   # Pad for context, but retain crop transform and original discovery box.
   px=max(6,round((x1-x0)*.2));py=max(6,round((y1-y0)*.3));cropbox=[max(0,x0-px),max(0,y0-py),min(w,x1+px),min(h,y1+py)]
   crop=ref.crop(cropbox);crop.save(out/f'part-{i}.png')
   result=analyzer.ask([crop],f'Examine this crop independently. Is the proposed {r["role"]} ({r["label"]}) visibly present? Return actual kind, role and its tight box in this CROP coordinates 0..1000. For port require an actual outlet/USB/control fitting, not dark upholstery or shadow. If absent present=false.',verification,max_tokens=240)
   cb=result['box'];cw,ch=crop.size;actual=[cropbox[k%2]+round(cb[k]*(cw if k%2==0 else ch)/1000) for k in range(4)]
   v=dict(id=f'part-{i}',sourceId=reference['id'],discovery=r,cropPixels=cropbox,verification=result,roiPixels=actual,status='verified-observation' if result['present'] and result['role']==r['role'] else 'unresolved')
   verified.append(v);draw.rectangle(actual,outline='red',width=2);draw.text((actual[0],actual[1]),f'{i}:{result["role"]}',fill='red')
   atomic_json(out/'parts.json',verified)
  overlay.save(out/'parts-overlay.png')
  for row in photos:
   if row['id']==reference['id']:continue
   path=source/row['file'];digest=hashlib.sha256(path.read_bytes()).hexdigest()
   if digest!=row['sha256']:raise ValueError('Photo hash mismatch')
   with Image.open(path) as im:image=ImageOps.exif_transpose(im).convert('RGB')
   result=analyzer.ask([ref,image], 'Compare candidate with reference furniture. Does candidate show the SAME upholstery colour/finish? Ignore lighting, but blue/grey is different from brown. Classify candidate use: whole furniture, closeup showing fabric/material/sewing, closeup electrical outlet plate, or other. clear=false if blurred or obstructed. Do not infer same finish just from belonging to same product.',classification,max_tokens=180)
   records.append(dict(id=row['id'],file=row['file'],sha256=digest,pixels=list(image.size),result=result))
   atomic_json(out/'auxiliary.json',records)
   print(row['id'][:8],result,flush=True)
 atomic_json(out/'execution.json',dict(seconds=time.perf_counter()-t,analyzer=analyzer.evidence,reference=reference['id'],productId=job['source']['productId']))

if __name__=='__main__':
 source,out,profile=map(Path,sys.argv[1:4]);run(source,out,json.loads(profile.read_text(encoding='utf-8-sig')))
