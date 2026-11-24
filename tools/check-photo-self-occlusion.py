from pathlib import Path
import sys,json
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'apps/ue/Tools'))
from PIL import Image
from quantized_photo import Analyzer,DIRECTION_SCHEMA,schema
from multiview_photos import DIRECTION_PROMPT
from reconstruction_recipe import atomic_json
source,out,pp=map(Path,sys.argv[1:4]);out.mkdir(exist_ok=False)
profile=json.loads(pp.read_text(encoding='utf-8-sig'));rows=json.loads((source/'photo-selection.json').read_text(encoding='utf-8'))['photos'];p=next(r for r in rows if r.get('assessment',{}).get('view')=='right' and r.get('file') and r.get('assessment',{}).get('same_finish'))
reference=next(r for r in rows if r.get('eligible') and r['assessment']['view']=='front')
cases=[('side',Image.open(source/reference['file']).convert('RGB'),Image.open(source/p['file']).convert('RGB'),dict(whole_object=True,view='right'),p['id'])]
fixture=ROOT/'artifacts/qwen-quality-20261116/4b448-production-context/results.json'
for product,ref,ident in [('114886','8f456d83','904beec0')]:
 # Saved benchmark refers to immutable local source photographs.
 for job in (Path.home()/'AppData/Local/Yohaku/Models/jobs').glob('*/job.json'):
  j=json.loads(job.read_text(encoding='utf-8-sig'))
  if j['source']['productId']==product:
   files=list(job.parent.glob('input-'+ident+'*.bin'));refs=list(job.parent.glob('input-'+ref+'*.bin'))
   if files and refs:cases.append(('external-occlusion',Image.open(refs[0]).convert('RGB'),Image.open(files[0]).convert('RGB'),dict(whole_object=False,view='front'),ident));break
if not any(c[0]=='external-occlusion' for c in cases):
 fixtures=ROOT/'artifacts/user-products/114886/Models/jobs'
 refs=list(fixtures.glob('*/input-8f456d83*.bin'));files=list(fixtures.glob('*/input-904beec0*.bin'))
 if not refs or not files:raise ValueError('Required external-occlusion negative fixture missing')
 cases.append(('external-occlusion',Image.open(refs[0]).convert('RGB'),Image.open(files[0]).convert('RGB'),dict(whole_object=False,view='front'),'904beec0'))
extra=(' Self-occlusion is NORMAL: a side view hides the far arm, far legs and most seat behind the furniture itself. '
       'This is still whole_object=true if the complete external silhouette fits in the frame and no external object blocks it. '
       'Do not require every part to be individually visible. External tables/pillows covering the outline, frame cropping or a detail-only photograph remain whole_object=false.')
results=[]
with Analyzer(dict(profile,photoAnalysisImageEdge=1024,photoAnalysisParallel=1),out,image_tokens=1024) as a:
 for name,ref,image,expected,ident in cases:
  for variant,prompt in [('old',DIRECTION_PROMPT),('self-occlusion',DIRECTION_PROMPT+extra)]:
   result=a.ask([ref,image],prompt,DIRECTION_SCHEMA)
   results.append(dict(case=name,id=ident,promptVariant=variant,expected=expected,actual=result));atomic_json(out/'results.json',results);print(name,variant,result,flush=True)
  blocking=schema(dict(externalBlocker=dict(type='boolean'),frameCropped=dict(type='boolean'),detailOnly=dict(type='boolean')))
  block=a.ask([ref,image], 'Inspect CANDIDATE photograph only. externalBlocker=true when a separate table, plant, person, cushion accessory or other object stands in front of and hides ANY portion of the target furniture. A coffee table in front of a sofa IS an external blocker even if most sofa is visible. The furniture hiding its own far legs/arm in a side view is NOT an external blocker. frameCropped=true only if the target silhouette runs beyond photo edge. detailOnly=true if this is a closeup of part rather than whole furniture.',blocking,max_tokens=180)
  results.append(dict(case=name,id=ident,promptVariant='separate-occlusion',expected=expected,actual=block));atomic_json(out/'results.json',results);print(name,'separate-occlusion',block,flush=True)
 atomic_json(out/'execution.json',a.evidence)
