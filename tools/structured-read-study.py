"""ADR-028 study: read part layouts with the local 4B from recorded jobs' main photos.

usage: structured-read-study.py OUT EDGE PREFIX...   (EDGE: 448/768/1024 image edge sent to the model)
Writes OUT/specs.json in the structured-study.py format. Read-only on the user's job folders.
"""
import json,os,sys,time
from pathlib import Path
root=Path(__file__).resolve().parents[1];sys.path.insert(0,str(root/'apps/ue/Tools'))
from PIL import Image,ImageOps
from quantized_photo import Analyzer
from structured_reading import read_layout,category_from_name,LayoutError

out=Path(sys.argv[1]);out.mkdir(parents=True,exist_ok=True);edge=int(sys.argv[2])
rt=json.load(open(os.environ['LOCALAPPDATA']+'/Yohaku/LocalGeneration/runtime.json',encoding='utf-8-sig'))
profile=dict(rt,photoAnalysisImageEdge=edge,photoAnalysisParallel=1)
jobs=Path(os.environ['LOCALAPPDATA'])/'Yohaku/Models/jobs';specs={}
with Analyzer(profile,out) as analyzer:
    for prefix in sys.argv[3:]:
        job_dir=next(p for p in jobs.iterdir() if p.name.startswith(prefix))
        job=json.load(open(job_dir/'job.json',encoding='utf-8'));source=job['source']
        variant=next(v for v in source['variants'] if v['id']==job['variantId'])
        photo=next(r for r in json.load(open(job_dir/'photo-selection.json',encoding='utf-8'))['photos'] if r['url']==variant['imageUrl'])
        d=source['dimensions'];size=(d['widthMm'],d['depthMm'],d['heightMm'])
        category=category_from_name(source['name'])
        started=time.perf_counter()
        try:
            if category is None:raise LayoutError('category not evident from the product name')
            with Image.open(job_dir/photo['file']) as im:image=ImageOps.exif_transpose(im).convert('RGB')
            answer,spec=read_layout(analyzer,image,category,size)
            specs[prefix]=dict(answer=answer,spec=spec,seconds=time.perf_counter()-started)
        except (LayoutError,ValueError) as error:
            specs[prefix]=dict(error=str(error),seconds=time.perf_counter()-started)
        print(prefix,category,json.dumps(specs[prefix].get('answer',specs[prefix].get('error')),ensure_ascii=False),f"{specs[prefix]['seconds']:.1f}s",flush=True)
(out/'specs.json').write_text(json.dumps({k:v for k,v in specs.items() if 'spec' in v},indent=1,ensure_ascii=False),encoding='utf-8')
(out/'answers.json').write_text(json.dumps(specs,indent=1,ensure_ascii=False),encoding='utf-8')
