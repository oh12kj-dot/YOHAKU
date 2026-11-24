"""Bounded shape-family search on fixed photographed cameras, CPU only."""
from pathlib import Path
import sys,json,copy,time
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'apps/ue/Tools'))
for p in ['triposr_packages','python_packages']:sys.path.insert(0,str(ROOT/'local-runtime'/p))
import numpy as np
from PIL import Image
from upholstery_reconstruction import build_part_graph
from photo_preparation import texture_inputs
from photo_camera import project,camera_for,to_world
from mesh_photo_camera import silhouette,mask_metrics
from multiview_texture import CAMERAS
from reconstruction_recipe import atomic_json
source,rp,out,pp=map(Path,sys.argv[1:5]);out.mkdir(exist_ok=False)
recipe=json.loads(rp.read_text(encoding='utf-8'));profile=json.loads(pp.read_text(encoding='utf-8-sig'))
manifest=json.loads((source/'manifest.json').read_text(encoding='utf-8'));images,_=texture_inputs(manifest['inputs']['photos'],source,profile)
reports=json.loads((source/'camera-fit-diagnostics.json').read_text(encoding='utf-8'))
base,faces,_,_=build_part_graph(recipe);height=np.ptp(base[:,2]);observations=[]
for row in reports:
 image=images[row['id']];mask=np.asarray(Image.fromarray(np.uint8(image[:,:,3]>.8)*255).resize((192,192),Image.Resampling.NEAREST))>127
 if row['accepted']:
  camera=copy.deepcopy(row['camera']);camera['focal']*=192/image.shape[0];camera['center']=(np.array(camera['center'])*192/image.shape[0]).tolist()
 elif row.get('parameters'):
  forward,right=map(np.asarray,CAMERAS[row['view']]);local=np.column_stack([base@right,base@forward,base[:,2]])/height
  y,x=np.where(mask);p=np.array(row['parameters']);p[5:]*=192/128;camera=camera_for(p,local,np.array([x.min(),y.min(),x.max(),y.max()]))
  camera['target']=(np.array(camera['target'])*height).tolist();camera['distance']*=height;camera=to_world(camera,forward,right)
 else:continue
 observations.append((row['view'],row['accepted'],camera,mask))
def measure(v,f):
 rows=[]
 for view,accepted,camera,mask in observations:
  xy,z=project(v,camera);pred=silhouette(xy,f,192);rows.append(dict(view=view,acceptedCamera=accepted,**mask_metrics(pred,mask)))
 return rows
score=lambda rows:sum(1-r['iou']+.025*r['meanBoundary']+.004*r['p95Boundary'] for r in rows)
before=measure(base,faces);bestscore=score(before);best=recipe;records=[];started=time.perf_counter()
for fullness in [30,45,60,75]:
 for depth in [100,125,145]:
  candidate=copy.deepcopy(recipe)
  for part in candidate['parts']:
   if part['role']=='back-cushion':part.update(fullnessMm=fullness,sizeMm=[part['sizeMm'][0],depth,part['sizeMm'][2]],cornerRadiusMm=min(45,depth/2-1))
  v,f,_,_=build_part_graph(candidate);metrics=measure(v,f)
  preserved=all(not b['acceptedCamera'] or (a['meanBoundary']<=b['meanBoundary']+.5 and a['iou']>=b['iou']-.01) for a,b in zip(metrics,before))
  value=score(metrics);records.append(dict(fullnessMm=fullness,depthMm=depth,metrics=metrics,preserved=preserved,score=value))
  if preserved and value<bestscore-.003:best=candidate;bestscore=value
  atomic_json(out/'search.json',dict(before=before,candidates=records,chosenScore=bestscore,baselineScore=score(before),seconds=time.perf_counter()-started))
  print(fullness,depth,round(value,4),preserved,flush=True)
best['fitting']=dict(method='bounded-cushion-profile-family-on-fixed-photo-cameras',seconds=time.perf_counter()-started,baselineScore=score(before),chosenScore=bestscore,photoIds=list(images),geometryStatus='requires-full-resolution-camera-recheck')
atomic_json(out/'recipe.json',best)
