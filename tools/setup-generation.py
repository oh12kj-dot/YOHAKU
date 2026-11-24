"""Writes the app's generation settings (%LOCALAPPDATA%/Yohaku/LocalGeneration/runtime.json) for the models in
apps/ue/Tools/generation-models.json. Every model file is checked by size and SHA-256 first; nothing is downloaded.
setup-generation.py [--output FILE]   the previous settings are kept beside it as runtime.previous.json"""
from pathlib import Path
import sys,json,os,hashlib,subprocess
root=Path(__file__).resolve().parents[1];sys.path.insert(0,str(root/'apps/ue/Tools'))
from comfy_runtime import MODELS,COMFY_REV
target=Path(sys.argv[sys.argv.index('--output')+1]) if '--output' in sys.argv else Path(os.environ['LOCALAPPDATA'])/'Yohaku/LocalGeneration/runtime.json'
live=Path(os.environ['LOCALAPPDATA'])/'Yohaku/LocalGeneration/runtime.json'
old=json.loads(live.read_text(encoding='utf-8')) if live.is_file() else {}
comfy=Path(old.get('comfyRoot','C:/AI/ComfyUI_windows_portable/ComfyUI'));local=root/'local-models'
assert subprocess.check_output(['git','-C',str(comfy),'rev-parse','HEAD'],text=True).strip()==COMFY_REV,'ComfyUI version differs'
paths={}
for role,row in MODELS.items():
    path=(local if row['root']=='local' else comfy)/row['path'];assert path.is_file(),f'missing model: {path} (from {row["repo"]} {row["revision"]})'
    assert path.stat().st_size==row['bytes'],f'size differs: {path}'
    with path.open('rb') as f:assert hashlib.file_digest(f,'sha256').hexdigest()==row['sha256'],f'checksum differs: {path}'
    paths[role]=path;print('OK',role,path.name,flush=True)
server=root/'local-runtime/llama-b12380-cuda12.4/llama-server.exe';assert server.is_file()
settings=dict(generator='TRELLIS.2',python=str(comfy.parent/'python_embeded/python.exe'),comfyRoot=str(comfy),localModels=str(local),
    triposrPackages=str(root/'local-runtime/triposr_packages'),simplificationPackages=str(root/'local-runtime/python_packages'),
    photoAnalysisBackend='llama.cpp',photoAnalysisModel=str(paths['photoModel']),photoAnalysisProjector=str(paths['photoProjector']),photoAnalysisServer=str(server))
target.parent.mkdir(parents=True,exist_ok=True)
if target==live and old and old.get('generator')!='TRELLIS.2':(target.parent/'runtime.previous.json').write_text(json.dumps(old,indent=2),encoding='utf-8')
temp=target.with_suffix('.tmp');temp.write_text(json.dumps(settings,indent=2),encoding='utf-8');temp.replace(target);print('wrote',target)
