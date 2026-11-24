from pathlib import Path
import sys,json
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'apps/ue/Tools'))
from PIL import Image
from quantized_photo import Analyzer,schema
from reconstruction_recipe import atomic_json
source,analysis,refined,out,pp=map(Path,sys.argv[1:6]);out.mkdir(exist_ok=False)
photos={p['id']:p for p in json.loads((source/'photo-selection.json').read_text(encoding='utf-8'))['photos'] if p.get('file')}
primary=json.loads((analysis/'execution.json').read_text(encoding='utf-8'))['reference']
aux=json.loads((refined/'auxiliary.json').read_text(encoding='utf-8'))
material=next(r for r in aux if r['result']['materialOnly'] and r['result']['sameFinish'])
images=[Image.open(source/photos[i]['file']).convert('RGB') for i in [primary,material['id']]]
s=schema(dict(sameUpholstery=dict(type='boolean'),surface=dict(type='string',enum=['woven','leather-like','unknown']),sheen=dict(type='string',enum=['matte','satin','glossy','unknown']),materialBox=dict(type='array',minItems=4,maxItems=4,items=dict(type='integer',minimum=0,maximum=1000))))
profile=json.loads(pp.read_text(encoding='utf-8-sig'))
with Analyzer(dict(profile,photoAnalysisImageEdge=1024,photoAnalysisParallel=1),out,image_tokens=1024) as a:
 result=a.ask(images,'First image is whole furniture, second is its material closeup. Are seat, arms, base and back cushions covered in the SAME upholstery colour AND texture? sameUpholstery must be false if visibly different fabrics/colours are used. surface describes appearance only, not true chemical composition. sheen describes the visible upholstery reflection. materialBox is a large clean RECTANGLE on a single upholstery surface in the SECOND IMAGE, coordinates 0..1000. Exclude background, furniture edges, stitches/seams, hard shadow. Keep the natural fine grain; it is needed as material pattern.',s,max_tokens=240)
 atomic_json(out/'groups.json',dict(result=result,sources=[primary,material['id']],execution=a.evidence))
 print(result)
