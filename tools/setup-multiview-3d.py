from pathlib import Path
import json,urllib.request,hashlib,concurrent.futures,os,sys
root=Path(__file__).resolve().parents[1]
def fetch(repo,rev,entry,dest):
 dest.parent.mkdir(parents=True,exist_ok=True)
 expected=entry.get('lfs',{}).get('sha256')
 if dest.exists() and (not expected or hashlib.file_digest(dest.open('rb'),'sha256').hexdigest()==expected):return
 print('Downloading',entry['rfilename'],entry.get('size'),flush=True)
 req=urllib.request.Request(f'https://huggingface.co/{repo}/resolve/{rev}/'+entry['rfilename'])
 with urllib.request.urlopen(req,timeout=120) as response,dest.with_suffix(dest.suffix+'.download').open('wb') as out:
  while chunk:=response.read(4*1024*1024):out.write(chunk)
 temp=dest.with_suffix(dest.suffix+'.download')
 if expected:assert hashlib.file_digest(temp.open('rb'),'sha256').hexdigest()==expected
 assert temp.stat().st_size==entry['size']
 temp.replace(dest);print('Verified',dest.name,flush=True)
models=[('tencent/Hunyuan3D-2mv','Hunyuan3D-2mv','hunyuan3d-dit-v2-mv/model.fp16.safetensors','3a761b539b29fe4ff64714813aa9560fd66f5de0')]
tasks=[]
for repo,name,only,revision in models:
 data=json.load(urllib.request.urlopen(f'https://huggingface.co/api/models/{repo}/revision/{revision}?blobs=true',timeout=30));assert data['sha']==revision
 selected=[e for e in data['siblings'] if e['rfilename']==only] if only else [e for e in data['siblings'] if '/' not in e['rfilename'] and (e['rfilename'].endswith(('.json','.safetensors','.jinja','.txt')) and e['rfilename'] not in ['README.md'])]
 for e in selected:tasks.append((repo,data['sha'],e,root/'local-models'/name/Path(e['rfilename']).name))
with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:list(pool.map(lambda a:fetch(*a),tasks))
(root/'tools/multiview-model-lock.json').write_text(json.dumps([dict(repo=r,revision=v,file=e['rfilename'],sha256=hashlib.file_digest(d.open('rb'),'sha256').hexdigest(),size=e['size'],local=str(d.relative_to(root))) for r,v,e,d in tasks],indent=2))
print('Multiview and photo-analysis models ready',flush=True)

import subprocess,importlib.metadata,shutil
assert subprocess.check_output(['git','-C',json.loads((Path(os.environ['LOCALAPPDATA'])/'Yohaku/LocalGeneration/runtime.json').read_text(encoding='utf-8-sig'))['comfyRoot'],'rev-parse','HEAD'],text=True).strip()=='b5cc8830279eae909a59de030af1e50761c36751','Review the multiview integration before updating ComfyUI'
assert importlib.metadata.version('transformers')=='5.15.1','The pinned photo-analysis runtime requires transformers 5.15.1'
profile=Path(os.environ['LOCALAPPDATA'])/'Yohaku/LocalGeneration/runtime.json'
current=json.loads(profile.read_text(encoding='utf-8-sig'))
backup=profile.with_name('runtime.before-multiview.json')
if not backup.exists():shutil.copy2(profile,backup)
current.update(generator='Hunyuan3D-2mv',multiviewCheckpoint=str(root/'local-models/Hunyuan3D-2mv/model.fp16.safetensors'))
if current.get('photoAnalysisBackend')!='llama.cpp':current['photoAnalysisModelRoot']=str(root/'local-models/Qwen3-VL-2B-Instruct')
from tempfile import NamedTemporaryFile
with NamedTemporaryFile(mode='w',encoding='utf-8',dir=profile.parent,delete=False,suffix='.tmp') as f:json.dump(current,f,ensure_ascii=False,indent=2);temp=Path(f.name)
temp.replace(profile)
print('Pinned multiview runtime configured',flush=True)
subprocess.run([sys.executable,str(root/'tools/setup-quantized-photo.py'),'--configure'],check=True)
