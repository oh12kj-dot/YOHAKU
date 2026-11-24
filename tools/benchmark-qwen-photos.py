from pathlib import Path
import sys,json,time,hashlib,threading,subprocess
from PIL import Image,ImageOps
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'apps/ue/Tools'))
if not hasattr(hashlib,'file_digest'):
 def file_digest(f,algorithm):
  h=hashlib.new(algorithm)
  for chunk in iter(lambda:f.read(8*1024*1024),b''):h.update(chunk)
  return h
 hashlib.file_digest=file_digest
from quantized_photo import Analyzer,ASSOCIATION_SCHEMA,DIRECTION_SCHEMA
from multiview_photos import ASSOCIATION_PROMPT,DIRECTION_PROMPT
OUT=ROOT/'artifacts/qwen-quality-20261116'
# Ground truth was manually checked on contact.jpg. Null means not visually decidable.
CASES=[('114886','8f456d83','904beec0',{'same_product':True,'same_finish':True,'same_configuration':True},{'whole_object':False,'view':'front'}),
 ('114886','8f456d83','6aaf4980',{'same_product':True,'same_finish':None,'same_configuration':True},{'whole_object':False,'view':None}),
 ('120694','3747aa5c','c3637cdf',{'same_product':True,'same_finish':True,'same_configuration':True},{'whole_object':True,'view':'front'}),
 ('120694','3747aa5c','ffa533cd',{'same_product':True,'same_finish':False,'same_configuration':True},{'whole_object':True,'view':'front'}),
 ('120694','3747aa5c','0a8c66a0',{'same_product':True,'same_finish':True,'same_configuration':False},{'whole_object':True,'view':None}),
 ('14486','eb1747fe','ffbf06ca',{'same_product':None,'same_finish':None,'same_configuration':None},{'whole_object':False,'view':None})]
def path(product,prefix):
 matches=list((ROOT/'artifacts/user-products'/product/'Models/jobs').glob('*/input-'+prefix+'*.bin'))
 assert matches
 return matches[0]
def img(p):
 with Image.open(p) as i:return ImageOps.exif_transpose(i).convert('RGB').copy()
def sample(stop,values):
 while not stop.is_set():
  try:
   s=subprocess.check_output(['nvidia-smi','--query-gpu=memory.used,utilization.gpu','--format=csv,noheader,nounits'],text=True,timeout=3).strip().splitlines()[0];values.append([time.time(),*[int(x.strip()) for x in s.split(',')]])
  except Exception:pass
  stop.wait(1)
def main():
 mode=sys.argv[1];trial=sys.argv[2] if len(sys.argv)>2 else '';base=json.loads((ROOT/'artifacts/quantized-photo/probe/profile.json').read_text(encoding='utf8'))
 if mode.startswith('8b'):
  p=json.loads((OUT/'candidate-profile.json').read_text(encoding='utf8'));base.update(p)
 base['photoAnalysisImageEdge']=int(mode[2:]);base['photoAnalysisParallel']=1
 dest=OUT/(mode+('-'+trial if trial else ''));dest.mkdir(exist_ok=True);(dest/'profile.json').write_text(json.dumps(base,ensure_ascii=False,indent=2),encoding='utf8')
 records=[];values=[];stop=threading.Event();thread=threading.Thread(target=sample,args=(stop,values),daemon=True);thread.start();started=time.perf_counter()
 try:
  with Analyzer(base,dest) as analyzer:
   for product,ref,cand,association,direction in CASES:
    rp,cp=path(product,ref),path(product,cand);images=[img(rp),img(cp)]
    for kind,prompt,schema,expected in [('association',ASSOCIATION_PROMPT,ASSOCIATION_SCHEMA,association),('direction',DIRECTION_PROMPT,DIRECTION_SCHEMA,direction)]:
     if trial=='production-context' and kind=='association':
      job=json.loads((rp.parent/'job.json').read_text(encoding='utf8'));source=job['source'];variant=next(v for v in source['variants'] if v['id']==job['variantId'])
      photos=json.loads((rp.parent/'photo-selection.json').read_text(encoding='utf8'))['photos']
      caption=lambda prefix:next(x['caption'] for x in photos if x['id'].startswith(prefix))
      context=dict(product=source['name'],selected_finish=variant['name'],reference_caption=caption(ref),candidate_caption=caption(cand))
      prompt += ' Product-page context (verify visually, do not assume it proves a match): '+json.dumps(context,ensure_ascii=False)
     if trial=='occlusion' and kind=='direction':prompt += ' Treat the object as incomplete if ANY part of its outline, legs, seat, or body is blocked by another object, even when most of it is visible or its direction is obvious. In that case whole_object must be false.'
     if trial=='lighting' and kind=='association':prompt += ' Distinguish upholstery material color from shadows, white balance and lighting. Only mark same_finish false when a visible material color or finish difference is clear; do not assume agreement when evidence is insufficient.'
     row=dict(product=product,reference=ref,candidate=cand,referenceSha256=hashlib.sha256(rp.read_bytes()).hexdigest(),candidateSha256=hashlib.sha256(cp.read_bytes()).hexdigest(),kind=kind,expected=expected)
     t=time.perf_counter()
     try:row['actual']=analyzer.ask(images,prompt,schema)
     except Exception as e:row['error']=repr(e)
     row['seconds']=time.perf_counter()-t;records.append(row)
     (dest/'results.json').write_text(json.dumps(records,ensure_ascii=False,indent=2),encoding='utf8')
     print(mode,product,cand,kind,row.get('actual',row.get('error')),round(row['seconds'],1),flush=True)
     if 'error' in row: return
 finally:
  stop.set();thread.join(4);(dest/'metrics.json').write_text(json.dumps(dict(totalSeconds=time.perf_counter()-started,gpuSamples=values),indent=2),encoding='utf8')
if __name__=='__main__':main()
