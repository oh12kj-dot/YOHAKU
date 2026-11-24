"""Re-run Hunyuan3D-2mv shape generation of a finished job with another decode resolution and face budget.
Same photos, seed and sampler; only the decoded octree resolution / simplification target differ. Study aid only.

usage: shape-resolution-study.py JOB_FOLDER OUT_FOLDER   (env OCTREE=256|384|512, FACES=50000)
Run with the worker's Python (runtime.json "python"). The job folder is never modified.
"""
from pathlib import Path
import json,os,shutil,sys,time
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,os.environ.get('YOHAKU_TOOLS',str(root/'apps/ue/Tools')))
source,out=Path(sys.argv[1]),Path(sys.argv[2])
assert source.resolve()!=out.resolve()
if out.exists():shutil.rmtree(out)
shutil.copytree(source,out,ignore=shutil.ignore_patterns('mesh.json','base-color.png','normal.png','roughness.png','metallic.png','raw-multiview-shape.npz','shape-timings.json'))
profile_path=Path(os.path.expandvars(r'%LOCALAPPDATA%/Yohaku/LocalGeneration/runtime.json'))
profile=json.loads(profile_path.read_text(encoding='utf-8-sig'));profile['_cacheRoot']=str(profile_path.parent/'multiview-cache');profile['_modelRoot']=''
sys.path.insert(0,profile['comfyRoot']);sys.path.insert(0,profile['triposrPackages']);sys.path.insert(0,profile['simplificationPackages'])
octree=int(os.environ.get('OCTREE','256'));faces=int(os.environ.get('FACES','50000'))
import multiview_reconstruction as mr
original_generate=mr.generate
def patch_nodes():
    import sys as _sys
    nh=_sys.modules['comfy_extras.nodes_hunyuan3d'];original=nh.VAEDecodeHunyuan3D.execute
    nh.VAEDecodeHunyuan3D.execute=classmethod(lambda cls,vae,samples,num_chunks,octree_resolution:original(vae,samples,num_chunks,octree))
import fast_simplification
simplify=fast_simplification.simplify
fast_simplification.simplify=lambda v,f,target_count=50000,**k:simplify(v,f,target_count=faces,**k) if len(f)>faces else (v,f)
job=json.loads((out/'job.json').read_text(encoding='utf-8-sig'))
manifest=json.loads((source/'manifest.json').read_text(encoding='utf-8'))
ids=manifest['inputs']['geometryInputIds'];chosen={p['view']:p for p in manifest['inputs']['photos'] if p['id'] in ids}
all_photos=json.loads((source/'photo-selection.json').read_text(encoding='utf-8'))['photos']
import builtins
real_import=builtins.__import__
patched=[False]
def hook(name,*a,**k):
    module=real_import(name,*a,**k)
    if name=='comfy_extras.nodes_hunyuan3d' and not patched[0]:
        patched[0]=True;patch_nodes()
    return module
builtins.__import__=hook
started=time.perf_counter()
mr.generate(job,profile,out,lambda text,*a:print(text,flush=True),all_photos,chosen)
builtins.__import__=real_import
print('octree',octree,'faces',faces,'seconds',round(time.perf_counter()-started,1))
