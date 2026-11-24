"""Replay the surface stage of a finished Hunyuan3D-2mv job in a copy, without re-running shape inference.

usage: surface-detail-study.py JOB_FOLDER OUT_FOLDER
Run with the worker's Python (runtime.json "python"). The job folder is never modified.
"""
from pathlib import Path
import json,os,shutil,sys,time
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,os.environ.get('YOHAKU_TOOLS',str(root/'apps/ue/Tools')))
import numpy as np

source,out=Path(sys.argv[1]),Path(sys.argv[2])
assert source.resolve()!=out.resolve()
if out.exists():shutil.rmtree(out)
shutil.copytree(source,out,ignore=shutil.ignore_patterns('mesh.json','base-color.png','normal.png','roughness.png','metallic.png'))
profile_path=Path(os.path.expandvars(r'%LOCALAPPDATA%/Yohaku/LocalGeneration/runtime.json'))
profile=json.loads(profile_path.read_text(encoding='utf-8-sig'));profile['_cacheRoot']=str(profile_path.parent/'multiview-cache');profile['_modelRoot']=''
sys.path.insert(0,profile['comfyRoot']);sys.path.insert(0,profile['triposrPackages']);sys.path.insert(0,profile['simplificationPackages'])
import photo_preparation
_texture_inputs=photo_preparation.texture_inputs
def _keep_texture_inputs(photos,folder,profile):
    images,records=_texture_inputs(photos,folder,profile)
    np.savez_compressed(Path(folder)/'texture-photos.npz',**images)  # registered-camera canvases for photo comparison
    return images,records
photo_preparation.texture_inputs=_keep_texture_inputs
if os.environ.get('PATCH'):          # PATCH=module.NAME=value[;...] for diagnostic experiments only
    import importlib
    for item in os.environ['PATCH'].split(';'):
        target,value=item.split('=',1);module,name=target.rsplit('.',1);setattr(importlib.import_module(module),name,float(value))
if os.environ.get('DETAIL_SCALE'):
    import multiview_texture;multiview_texture.DETAIL_SCALE=float(os.environ['DETAIL_SCALE'])
if os.environ.get('KEEP_PLAN') and (out/'material-plan.json').exists():
    # Reuse the job's own material analysis (no new VLM answer) by binding it to the current sampling code.
    import hashlib
    plan=json.loads((out/'material-plan.json').read_text(encoding='utf-8'))
    plan['analysis']['materialSamplingCodeHash']=hashlib.sha256((Path(os.environ.get('YOHAKU_TOOLS',str(root/'apps/ue/Tools')))/'material_synthesis.py').read_bytes()).hexdigest()
    (out/'material-plan.json').write_text(json.dumps(plan,ensure_ascii=False),encoding='utf-8')
job=json.loads((out/'job.json').read_text(encoding='utf-8-sig'))
manifest=json.loads((source/'manifest.json').read_text(encoding='utf-8'))
if (source/'reviewed-reconstruction-run.json').exists():
    # Reviewed part path: replay with the job's retained generated material (no GPU material inference).
    from reviewed_reconstruction import match,reconstruct
    photos=json.loads((source/'photo-selection.json').read_text(encoding='utf-8'))['photos']
    bound=match(job,photos);assert bound,'reviewed template no longer matches'
    started=time.perf_counter()
    reconstruct(job,profile,out,lambda text:print(text,flush=True),photos,bound,material_study=out/'material-generation')
    print('reviewed seconds',round(time.perf_counter()-started,1));sys.exit(0)
ids=manifest['inputs']['geometryInputIds'];inputs=[p for p in manifest['inputs']['photos'] if p['id'] in ids]
# HOLDOUT=<id prefix>: leave that photo out of the surface so its faces are synthesized; its canvas is
# added to texture-photos.npz afterwards so photo-match.py (CAMERAS=<full run>) can compare against it.
hold=os.environ.get('HOLDOUT');held=[p for p in inputs if hold and p['id'].startswith(hold)]
selection=json.loads((source/'photo-selection.json').read_text(encoding='utf-8'))['photos']
if hold:
    inputs=[p for p in inputs if p not in held];selection=[p for p in selection if not p['id'].startswith(hold)]
    held+=[p for p in json.loads((source/'photo-selection.json').read_text(encoding='utf-8'))['photos'] if p['id'].startswith(hold) and p.get('file') and not held]
shape=np.load(out/'raw-multiview-shape.npz')
from multiview_reconstruction import write_surface
if os.environ.get('DEBUG_PHOTO'):
    # Diagnostic: write the projected photo RGB (seen texels) and detail layer instead of the material.
    import material_synthesis
    from PIL import Image
    original=material_synthesis.generate_atlas
    def debug(positions,normals,valid,observed,seen,plan,out,photos,detail=None,detail_weight=None):
        result=original(positions,normals,valid,observed,seen,plan,out,photos,detail=detail,detail_weight=detail_weight)
        rgb=np.where(seen[:,:,None],observed,.5);Image.fromarray(np.uint8(np.clip(rgb[::-1],0,1)*255)).save(Path(out)/'base-color.png')
        Image.fromarray(np.uint8(np.clip(detail[::-1]*128,0,255))).save(Path(out)/'detail-debug.png')
        return result
    material_synthesis.generate_atlas=debug
started=time.perf_counter()
write_surface(job,out,shape['vertices'],shape['faces'],inputs,selection,len(inputs)==1,lambda text:print(text,flush=True),profile)
if held:
    saved=dict(np.load(out/'texture-photos.npz'));extra,_=_texture_inputs(held[:1],out,profile);saved.update(extra)
    np.savez_compressed(out/'texture-photos.npz',**saved)
print('surface seconds',round(time.perf_counter()-started,1))
