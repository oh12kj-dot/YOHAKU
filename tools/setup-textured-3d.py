"""Prepare the isolated, pinned local textured reconstruction runtime."""
from pathlib import Path
import hashlib,json,os,shutil,subprocess,sys,urllib.request,importlib.metadata

root=Path(__file__).resolve().parents[1]
if sys.version_info[:2]!=(3,13):raise SystemExit('Use the existing ComfyUI Python 3.13 for this runtime.')
import torch
assert torch.cuda.is_available(),'CUDA-capable Torch is required'


def digest(path):
    with path.open('rb') as file:return hashlib.file_digest(file,'sha256').hexdigest()


def download(url,target,expected,size=None):
    if target.exists() and digest(target)==expected:return
    target.parent.mkdir(parents=True,exist_ok=True)
    temp=target.with_suffix('.download');total=0
    with urllib.request.urlopen(url,timeout=90) as response,temp.open('wb') as file:
        while chunk:=response.read(1024*1024):
            total+=len(chunk)
            if size is not None and total>size:raise ValueError('Model download exceeded the pinned size')
            file.write(chunk)
    assert (size is None or total==size) and digest(temp)==expected
    temp.replace(target)


def packages(target,lock):
    target.mkdir(parents=True,exist_ok=True)
    installed={d.metadata['Name'].lower().replace('_','-'):d.version for d in importlib.metadata.distributions(path=[str(target)])}
    requirements=[line.strip() for line in lock.read_text(encoding='utf-8-sig').splitlines() if line.strip() and not line.startswith('#')]
    if all(installed.get(line.split('==')[0].lower().replace('_','-'))==line.split('==')[1] for line in requirements):return
    subprocess.run([sys.executable,'-m','pip','install','--disable-pip-version-check','--no-deps','--target',str(target),'-r',str(lock)],check=True)

repo=root/'local-runtime/TripoSR';revision='107cefdc244c39106fa830359024f6a2f1c78871'
if not repo.exists():
    subprocess.run(['git','clone','--no-checkout','https://github.com/VAST-AI-Research/TripoSR.git',str(repo)],check=True)
    subprocess.run(['git','-C',str(repo),'checkout','--detach',revision],check=True)
assert subprocess.check_output(['git','-C',str(repo),'rev-parse','HEAD'],text=True).strip()==revision
assert not subprocess.check_output(['git','-C',str(repo),'status','--porcelain'],text=True).strip(),'Keep the pinned third-party source unchanged'
model=root/'local-models/triposr';model.mkdir(parents=True,exist_ok=True)
source=json.loads((root/'tools/triposr-model.json').read_text(encoding='utf-8-sig'))
for entry in source['files']:
    download(f"https://huggingface.co/{source['repo']}/resolve/{source['revision']}/{entry['rfilename']}",model/entry['rfilename'],entry['sha256'],entry['size'])
dino=json.loads((root/'tools/triposr-dino.json').read_text(encoding='utf-8-sig'))
download(f"https://huggingface.co/{dino['repo']}/resolve/{dino['revision']}/config.json",model/'dino/config.json',dino['sha256'])
segmentation=model/'segmentation';segmentation.mkdir(exist_ok=True)
seg_hash='309c8469258dda742793dce0ebea8e6dd393174f89934733ecc8b14c76f4ddd8'
cache=Path.home()/'.u2net/u2netp.onnx'
if cache.exists() and digest(cache)==seg_hash:shutil.copy2(cache,segmentation/'u2netp.onnx')
else:download('https://github.com/danielgatis/rembg/releases/download/v0.0.0/u2netp.onnx',segmentation/'u2netp.onnx',seg_hash)
packages(root/'local-runtime/triposr_packages',root/'tools/textured-3d-requirements.lock')
packages(root/'local-runtime/triposr_transformers',root/'tools/textured-3d-transformers.lock')
shutil.copy2(repo/'LICENSE',model/'LICENSE')
profile=Path(os.environ['LOCALAPPDATA'])/'Yohaku/LocalGeneration/runtime.json';profile.parent.mkdir(parents=True,exist_ok=True)
current=json.loads(profile.read_text(encoding='utf-8-sig')) if profile.exists() else {}
if current.get('generator')=='Hunyuan3D-2mv':
    print('Multiview runtime is already active; keeping its configuration.');sys.exit(0)
backup=profile.with_name('runtime.before-textures.json')
if profile.exists() and not backup.exists():shutil.copy2(profile,backup)
current.update({'python':sys.executable,'generator':'TripoSR','triposrRoot':str(repo),'triposrModelRoot':str(model),'triposrPackages':str(root/'local-runtime/triposr_packages'),'triposrTransformers':str(root/'local-runtime/triposr_transformers'),'simplificationPackages':str(root/'local-runtime/python_packages'),'segmentationModelRoot':str(segmentation),'triposrCheckpointSha256':source['files'][1]['sha256']})
temp=profile.with_suffix('.tmp');temp.write_text(json.dumps(current,indent=2),encoding='utf-8');temp.replace(profile)
print('Textured reconstruction runtime prepared; existing ComfyUI environment unchanged.')
