"""Create a new immutable aligned version from a retained generation job."""
from pathlib import Path
import sys,json,hashlib,shutil,uuid,time
import numpy as np
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'apps/ue/Tools'))
from mesh_alignment import align
from multiview_cache import result_files,digest
from reconstruction_recipe import atomic_json,collision_parts,clean_surface

def rebuild(original,out):
 original=Path(original);out=Path(out);assert not out.exists(),'Use a fresh output folder'
 manifest=json.loads((original/'manifest.json').read_text(encoding='utf-8'))
 assert manifest['version'] in (4,5)
 files=result_files(manifest);recipe=json.loads((original/'recipe.json').read_text(encoding='utf-8'));files['conditioning.json']=recipe['conditioningHash']
 for name,sha in files.items():
  assert Path(name).name==name and (sha is None or digest(original/name)==sha),'Original asset evidence changed'
 source=np.load(original/'raw-multiview-shape.npz');bounds=np.stack([source['vertices'].min(0),source['vertices'].max(0)])
 mesh=json.loads((original/'mesh.json').read_text(encoding='utf-8'));dims=np.array(manifest['sizeMm']);v=np.array(mesh['vertices']);f=np.array(mesh['triangles']).reshape(-1,3)
 origin=np.array([(bounds[0,0]+bounds[1,0])/2,(bounds[0,1]+bounds[1,1])/2,bounds[0,2]])
 raw=v*((bounds[1]-bounds[0])/dims)+origin
 corrected,report=align(raw,f);assert report['applied'],'No supported correction; original unchanged'
 low,high=corrected.min(0),corrected.max(0);center=np.array([(low[0]+high[0])/2,(low[1]+high[1])/2,low[2]])
 fitted=(corrected-center)*dims/(high-low)
 fitted,f,uv,colors,removed=clean_surface(fitted,f,np.array(mesh['uvs']),np.array(mesh['colors']))
 assert removed==0 and len(fitted)==len(v),'Reprocessing must preserve texture topology'
 out.mkdir(parents=True)
 for name in files:shutil.copyfile(original/name,out/name)
 report.update(originalAssetId=manifest['id'],originalManifestHash=digest(original/'manifest.json'),rawShapeHash=digest(original/'raw-multiview-shape.npz'))
 mesh['vertices']=fitted.tolist();mesh['triangles']=f.reshape(-1).tolist();mesh['uvs']=uv.tolist();mesh['colors']=colors.tolist();atomic_json(out/'mesh.json',mesh)
 recipe['alignment']=report;recipe.setdefault('sources',{})['mesh_alignment.py']=digest(ROOT/'apps/ue/Tools/mesh_alignment.py');atomic_json(out/'recipe.json',recipe)
 quality=json.loads((original/'quality.json').read_text(encoding='utf-8'));quality['geometry']['alignment']=report;atomic_json(out/'quality.json',quality)
 manifest.update(id='study-mv-'+uuid.uuid4().hex,name=manifest['name']+' / 軸補正版',generatedAt=time.strftime('%Y-%m-%dT%H:%M:%SZ',time.gmtime()),parts=collision_parts(fitted,f))
 for name in ['mesh','recipe','quality']:manifest[name+'Hash']=digest(out/(name+'.json'))
 atomic_json(out/'manifest.json',manifest);atomic_json(out/'alignment.json',report)
 print(json.dumps(dict(id=manifest['id'],report=report),ensure_ascii=False))
if __name__=='__main__':rebuild(*sys.argv[1:])
