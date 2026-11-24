"""Diagnostic: locate source material samples, not texture projection coordinates."""
from pathlib import Path
import sys,json
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'apps/ue/Tools'))
from quantized_photo import Analyzer,schema
from PIL import Image

source,profile_path,target=map(Path,sys.argv[1:4]);target.mkdir(parents=True,exist_ok=False)
profile=json.loads(profile_path.read_text(encoding='utf-8-sig'));profile['photoAnalysisParallel']=1
material_schema=schema(dict(materials=dict(type='array',minItems=1,maxItems=6,items=schema(dict(
    name=dict(type='string'),kind=dict(type='string',enum=['fabric','wood','metal','plastic','glass','other']),
    sampleBox=dict(type='array',minItems=4,maxItems=4,items=dict(type='integer',minimum=0,maximum=1000)),
    note=dict(type='string'))))))
prompt=('Identify the distinct surface MATERIALS of this furniture. For each, give a small rectangular sample '
    'of clean visible material, without any background, object silhouette, seam, handle, leg outline or cast shadow. '
    'sampleBox=[left,top,right,bottom] in 0..1000 relative to the ORIGINAL full image. '
    'Choose an interior surface patch, not the whole component. Do not invent invisible materials. '
    'The sample will be used to synthesize a new tileable material; the product photograph will NOT be projected onto the mesh. '
    'Return JSON only.')
with Image.open(source) as image:
    image=image.convert('RGB')
    with Analyzer(profile,target) as analyzer:
        result=analyzer.ask([image],prompt,material_schema)
        (target/'analysis-execution.json').write_text(json.dumps(analyzer.evidence,indent=2),encoding='utf-8')
    (target/'regions.json').write_text(json.dumps(result,ensure_ascii=False,indent=2),encoding='utf-8')
    for index,row in enumerate(result['materials']):
        box=row['sampleBox'];pixels=[round(v*(image.width if i%2==0 else image.height)/1000) for i,v in enumerate(box)]
        if pixels[2]<=pixels[0] or pixels[3]<=pixels[1]:continue
        image.crop(pixels).save(target/f'sample-{index}-{row["kind"]}.png')
