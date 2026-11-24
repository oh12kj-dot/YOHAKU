"""Install hash-pinned official photo-analysis files into this workspace only."""
from pathlib import Path
import concurrent.futures,hashlib,json,urllib.request,zipfile,time,sys,os,shutil
ROOT=Path(__file__).resolve().parents[1]
MODEL=ROOT/'local-models/Qwen3-VL-4B-Instruct-GGUF'
RUNTIME=ROOT/'local-runtime/llama-b12380-cuda12.4'
REV='1cd86afb9a95c410a6038ab3b40d8b578c892266'
FILES=[
 ('https://huggingface.co/Qwen/Qwen3-VL-4B-Instruct-GGUF/resolve/'+REV+'/Qwen3VL-4B-Instruct-Q4_K_M.gguf',MODEL/'Qwen3VL-4B-Instruct-Q4_K_M.gguf','66358cb18bb6b3b1b6675aa412c7a88ef01d228f481184d13668e5201c730a0a'),
 ('https://huggingface.co/Qwen/Qwen3-VL-4B-Instruct-GGUF/resolve/'+REV+'/mmproj-Qwen3VL-4B-Instruct-Q8_0.gguf',MODEL/'mmproj-Qwen3VL-4B-Instruct-Q8_0.gguf','30ba2c7dd3127a4561b6cba9d13d0f711c91bdb38742e2f56d73c8cb596bd06d'),
 ('https://github.com/ggml-org/llama.cpp/releases/download/b12380/llama-b12380-bin-win-cuda-12.4-x64.zip',RUNTIME/'llama.zip','a6299bf3e517ff7d43d276444bbd5da4c1286a0a568c08a1a9b7c87ce5aeb412'),
 ('https://github.com/ggml-org/llama.cpp/releases/download/b12380/cudart-llama-bin-win-cuda-12.4-x64.zip',RUNTIME/'cudart.zip','8c79a9b226de4b3cacfd1f83d24f962d0773be79f1e7b75c6af4ded7e32ae1d6')]
def digest(p):
 with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
def fetch(item):
 url,dest,sha=item;dest.parent.mkdir(parents=True,exist_ok=True)
 if not dest.exists() or digest(dest)!=sha:
  print('Downloading',dest.name,flush=True);temp=dest.with_suffix(dest.suffix+'.download')
  with urllib.request.urlopen(url,timeout=120) as response,temp.open('wb') as f:
   while chunk:=response.read(4*1024*1024):f.write(chunk)
  assert digest(temp)==sha,'Download checksum failed: '+dest.name
  temp.replace(dest)
 print('Verified',dest.name,dest.stat().st_size,flush=True)
 if dest.suffix=='.zip':
  with zipfile.ZipFile(dest) as z:
   for name in z.namelist():assert Path(dest.parent/name).resolve().is_relative_to(dest.parent.resolve())
   z.extractall(dest.parent)
 return dict(url=url,path=str(dest.relative_to(ROOT)),sha256=sha,size=dest.stat().st_size)
if __name__=='__main__':
 with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:records=list(pool.map(fetch,FILES))
 (ROOT/'tools/quantized-photo-model-lock.json').write_text(json.dumps(dict(modelRevision=REV,runtime='b12380',files=records),indent=2),encoding='utf-8')
 (RUNTIME/'runtime-lock.json').write_text(json.dumps(dict(release='b12380',files={p.name:digest(p) for p in RUNTIME.iterdir() if p.suffix in ['.exe','.dll']}),indent=2),encoding='utf-8')
 if '--configure' in sys.argv:
  path=Path(os.environ['LOCALAPPDATA'])/'Yohaku/LocalGeneration/runtime.json'
  backup=path.with_name('runtime.before-quantized-photo.json')
  if not backup.exists():shutil.copy2(path,backup)
  profile=json.loads(path.read_text(encoding='utf-8-sig'))
  profile.update(photoAnalysisBackend='llama.cpp',photoAnalysisModelRoot=str(MODEL),
    photoAnalysisModel=str(MODEL/'Qwen3VL-4B-Instruct-Q4_K_M.gguf'),photoAnalysisProjector=str(MODEL/'mmproj-Qwen3VL-4B-Instruct-Q8_0.gguf'),photoAnalysisServer=str(RUNTIME/'llama-server.exe'))
  temp=path.with_suffix('.quantized.tmp');temp.write_text(json.dumps(profile,ensure_ascii=False,indent=2),encoding='utf-8');temp.replace(path)
  print('Configured quantized GPU photo analysis',flush=True)
