from pathlib import Path
import sys,json
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'apps/ue/Tools'))
from PIL import Image,ImageDraw
from quantized_photo import Analyzer,schema
from reconstruction_recipe import atomic_json
source,analysis,out,pp=map(Path,sys.argv[1:5]);out.mkdir(exist_ok=False)
primary=json.loads((analysis/'execution.json').read_text(encoding='utf-8'))['reference']
photos=json.loads((source/'photo-selection.json').read_text(encoding='utf-8'))['photos'];p=next(p for p in photos if p['id']==primary)
im=Image.open(source/p['file']).convert('RGB')
point=dict(type='array',minItems=2,maxItems=2,items=dict(type='integer',minimum=0,maximum=1000))
curve=schema(dict(visible=dict(type='boolean'),points=dict(type='array',minItems=2,maxItems=5,items=point)))
s=schema(dict(seams=dict(type='array',minItems=0,maxItems=3,items=curve)))
profile=json.loads(pp.read_text(encoding='utf-8-sig'))
with Analyzer(dict(profile,photoAnalysisImageEdge=1024,photoAnalysisParallel=1),out,image_tokens=1024) as a:
 result=a.ask([im], 'Trace at most three clearly visible STITCHED seams or raised piping lines on this furniture. Prioritize the long seam across the FRONT edge of the seat cushion and the vertical sewn edge of an arm. Do not trace mere shadows, cracks in the material grain, gaps between cushions or the furniture silhouette. Each points array is a polyline in FULL IMAGE coordinates [x,y] 0..1000. visible=false if no clear stitch or piping is visible.',s,max_tokens=900)
 curves=[];overlay=im.copy();draw=ImageDraw.Draw(overlay)
 for i,c in enumerate(result['seams']):
  points=[[round(x*im.width/1000),round(y*im.height/1000)] for x,y in c['points']]
  curves.append(dict(id=f'seam-{i}',sourceId=primary,sha256=p['sha256'],pointsPixels=points,visible=c['visible']))
  if c['visible']:draw.line([tuple(p) for p in points],fill='red',width=3)
 overlay.save(out/'seams-overlay.png');atomic_json(out/'seams.json',dict(curves=curves,execution=a.evidence));print(result)
