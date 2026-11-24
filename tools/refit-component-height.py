"""Create an immutable reviewed candidate from retained raw geometry; never edits the source model."""
from pathlib import Path
import sys,json,hashlib,shutil,uuid,time
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'apps/ue/Tools'))

def refit(old,raw_job,target,profile):
 import numpy as np
 from multiview_reconstruction import finish_surface
 from reconstruction_recipe import atomic_json,collision_parts
 assert not target.exists(),'Destination must be new'
 manifest=json.loads((old/'manifest.json').read_text(encoding='utf-8'))
 assert manifest['version'] in (4,5)
 shutil.copytree(old,target)
 raw=np.load(raw_job/'raw-multiview-shape.npz')
 inputs=manifest['inputs']['photos'];source=manifest['source']
 dims=np.array([source['dimensions'][k] for k in ['widthMm','depthMm','heightMm']])
 v,f,uv,colors,removed,alignment,appearance=finish_surface(raw['vertices'],raw['faces'],dims,inputs,target,len(inputs)==1,print,source)
 fit=json.loads((target/'dimension-fit.json').read_text(encoding='utf-8'))
 atomic_json(target/'mesh.json',dict(version=2,units='mm-x-depth-height',vertices=v.round(4).tolist(),triangles=f.reshape(-1).tolist(),uvs=uv.round(7).tolist(),colors=colors.tolist()))
 sha=lambda name:hashlib.sha256((target/name).read_bytes()).hexdigest()
 for name in ('recipe.json','quality.json'):
  record=json.loads((target/name).read_text(encoding='utf-8'));record['dimensionFit']=fit
  record['alignment']=alignment if name=='recipe.json' else record.get('alignment',alignment)
  if name=='recipe.json':record['texture']=appearance
  else:
   record['appearance']=appearance;record['dimensions']['status']='partial-height-estimated';record['dimensions']['fittedSizeMm']=fit['fittedSizeMm']
   record['dimensions']['officialResearch']['summary']+=f' 掲載高さは本体のみ。生成モデル全高{fit["fittedSizeMm"][2]/10:.1f}cmは形状比からの推定です。'
   record['geometry'].update(vertices=len(v),triangles=len(f),removedSubthresholdTriangles=removed,alignment=alignment)
  atomic_json(target/name,record)
 for material in manifest['materials'].values():material['sha256']=sha(material['file'])
 manifest.update(version=6,id='study-mv-'+uuid.uuid4().hex,name=manifest['name']+' / 全高推定',sizeMm=fit['fittedSizeMm'],dimensionStatus='partial-height-estimated',dimensionFit=fit,
  meshHash=sha('mesh.json'),recipeHash=sha('recipe.json'),qualityHash=sha('quality.json'),parts=collision_parts(v,f),generatedAt=time.strftime('%Y-%m-%dT%H:%M:%SZ',time.gmtime()))
 manifest.setdefault('reconstructionMode','multiview');manifest.setdefault('warning','');manifest['inferred'].append('estimated-total-height')
 manifest['inputs']['textureContributions']=appearance['contributions']
 atomic_json(target/'manifest.json',manifest)
 print(json.dumps(dict(id=manifest['id'],sizeMm=manifest['sizeMm']),ensure_ascii=False))

if __name__=='__main__':
 old,raw_job,target,profile_path=map(Path,sys.argv[1:5]);profile=json.loads(profile_path.read_text(encoding='utf-8'))
 for key in ('triposrPackages','simplificationPackages'):sys.path.insert(0,profile[key])
 refit(old,raw_job,target,profile)
