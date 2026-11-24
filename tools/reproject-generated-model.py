"""Reprocess retained real inputs through the same surface stage used by generation."""
from pathlib import Path
import sys,json,shutil,uuid,time,os
import numpy as np
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'apps/ue/Tools'))
from multiview_cache import result_files,digest
from reconstruction_recipe import atomic_json,collision_parts

def rebuild(original,out):
 original=Path(original);out=Path(out);assert not out.exists(),'Use a fresh output folder'
 profile=json.loads((Path(os.environ['LOCALAPPDATA'])/'Yohaku/LocalGeneration/runtime.json').read_text(encoding='utf-8-sig'))
 sys.path.insert(0,profile['triposrPackages']);sys.path.insert(0,profile['simplificationPackages'])
 from multiview_reconstruction import finish_surface
 manifest=json.loads((original/'manifest.json').read_text(encoding='utf-8'));assert manifest['version'] in (4,5)
 files=result_files(manifest);recipe=json.loads((original/'recipe.json').read_text(encoding='utf-8'));files['conditioning.json']=recipe['conditioningHash']
 for name,sha in files.items():assert Path(name).name==name and (sha is None or digest(original/name)==sha),'Original evidence changed'
 out.mkdir(parents=True)
 for name in files:shutil.copyfile(original/name,out/name)
 raw=np.load(original/'raw-multiview-shape.npz');dims=np.array(manifest['sizeMm']);inputs=manifest['inputs']['photos']
 v,f,uv,colors,removed,alignment,appearance=finish_surface(raw['vertices'],raw['faces'],dims,inputs,out,manifest['version']==5,print)
 alignment.update(originalAssetId=manifest['id'],originalManifestHash=digest(original/'manifest.json'),rawShapeHash=digest(original/'raw-multiview-shape.npz'))
 atomic_json(out/'mesh.json',dict(version=2,units='mm-x-depth-height',vertices=v.round(4).tolist(),triangles=f.reshape(-1).tolist(),uvs=uv.round(7).tolist(),colors=colors.tolist()))
 recipe.update(alignment=alignment,texture=appearance)
 for name in ['photo_camera.py','mesh_alignment.py','multiview_texture.py','multiview_reconstruction.py']:recipe.setdefault('sources',{})[name]=digest(ROOT/'apps/ue/Tools'/name)
 atomic_json(out/'recipe.json',recipe)
 quality=json.loads((original/'quality.json').read_text(encoding='utf-8'));quality['geometry'].update(alignment=alignment,vertices=len(v),triangles=len(f),removedSubthresholdTriangles=removed);quality['appearance']=appearance;atomic_json(out/'quality.json',quality)
 manifest.update(id='study-mv-'+uuid.uuid4().hex,name=manifest['name']+' / 撮影角度補正版',generatedAt=time.strftime('%Y-%m-%dT%H:%M:%SZ',time.gmtime()),parts=collision_parts(v,f))
 manifest['inputs']['textureContributions']=appearance['contributions']
 for role,row in manifest['materials'].items():row['sha256']=digest(out/row['file'])
 for name in ['mesh','recipe','quality']:manifest[name+'Hash']=digest(out/(name+'.json'))
 atomic_json(out/'manifest.json',manifest);atomic_json(out/'cameras.json',appearance['cameras'])
 print(json.dumps(dict(id=manifest['id'],appearance=appearance),ensure_ascii=False))
if __name__=='__main__':rebuild(*sys.argv[1:])
