"""Bounded CPU cage fitting against independent photographed silhouettes.

Only observed upper upholstery depth is varied. Camera poses remain fixed while
comparing candidates, and accepted front/rear views cannot be sacrificed to the
side. This is a measured refinement experiment, not hidden-shape recovery.
"""
import numpy as np
from PIL import Image
from mesh_photo_camera import silhouette,mask_metrics
from photo_camera import project,camera_for,to_world
from multiview_texture import CAMERAS

def refine(vertices,faces,photos,cameras):
 v=np.asarray(vertices,float);span=np.ptp(v,axis=0);height=span[2];tests=[]
 for row in cameras:
  if row['id'] not in photos:continue
  photo=photos[row['id']];mask=np.asarray(Image.fromarray(np.uint8(photo[:,:,3]>.8)*255).resize((192,192),Image.Resampling.NEAREST))>127
  if row['accepted']:camera=dict(row['camera'])
  elif row.get('parameters') and row['view'] in ['left','right']:
   forward,right=map(np.asarray,CAMERAS[row['view']]);local=np.column_stack([v@right,v@forward,v[:,2]])/height
   ys,xs=np.where(mask);p=np.array(row['parameters']);p[5:]*=192/128
   c=camera_for(p,local,np.array([xs.min(),ys.min(),xs.max(),ys.max()]))
   c['target']=(np.array(c['target'])*height).tolist();c['distance']*=height
   camera=to_world(c,forward,right)
   # Reconstructed rejected-camera pose is explicitly experimental, not an
   # accepted spatial material registration.
  else:continue
  if row['accepted']:
   scale=192/photo.shape[0];camera['focal']*=scale;camera['center']=(np.array(camera['center'])*scale).tolist()
  tests.append((row['id'],bool(row['accepted']),camera,mask))
 if len(tests)<3:return v,dict(status='not-attempted',reason='independent-side-observation-required')
 def measure(points):
  reports=[]
  for ident,accepted,camera,mask in tests:
   xy,z=project(points,camera)
   if np.any(z<=0):return None
   pred=silhouette(xy,faces,192);m=mask_metrics(pred,mask);reports.append(dict(id=ident,acceptedCamera=accepted,**m))
  return reports
 before=measure(v);center=np.median(v[(v[:,2]>height*.60)&(np.abs(v[:,0])<span[0]*.4),1])
 zweight=np.clip((v[:,2]-height*.54)/(height*.18),0,1);zweight=zweight*zweight*(3-2*zweight)
 xweight=np.clip((span[0]*.48-np.abs(v[:,0]))/(span[0]*.12),0,1)
 weight=zweight*xweight
 score=lambda ms:sum(1-r['iou']+.02*r['meanBoundary'] for r in ms)
 baseline=score(before);best=v;best_score=baseline;chosen=1.;candidates=[]
 for factor in [.55,.7,.85,1.,1.15]:
  trial=v.copy();trial[:,1]+=weight*(factor-1)*(v[:,1]-center)
  if np.max(np.abs(np.ptp(trial,axis=0)-span))>.01:
   candidates.append(dict(factor=factor,status='rejected-dimensions'));continue
  metrics=measure(trial)
  preserved=all(not b['acceptedCamera'] or (a['iou']>=b['iou']-.003 and a['meanBoundary']<=b['meanBoundary']+.15) for a,b in zip(metrics,before))
  trial_score=score(metrics);candidates.append(dict(factor=factor,metrics=metrics,preserved=preserved,score=trial_score))
  if preserved and trial_score<best_score-.005:best=trial;best_score=trial_score;chosen=factor
 return best,dict(status='accepted-measured-refinement' if chosen!=1 else 'retained-no-qualified-improvement',parameter='upper-upholstery-depth',chosenFactor=chosen,before=before,after=measure(best),candidates=candidates,hiddenShape='unverified')
