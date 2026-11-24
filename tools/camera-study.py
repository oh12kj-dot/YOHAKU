"""camera-study.py OUT [product ...] : fits the photo camera of each generated shape (generation-study.py) with the app's own code."""
from pathlib import Path
import sys,json,time,importlib.util
spec=importlib.util.spec_from_file_location('study',Path(__file__).with_name('generation-study.py'));S=importlib.util.module_from_spec(spec);spec.loader.exec_module(S)
import numpy as np
from PIL import Image
from mesh_alignment import align
from photo_preparation import normalized_foreground
from photo_camera import project
from mesh_photo_camera import fit_mesh
from mesh_photo_camera import silhouette
out=Path(sys.argv[1]).resolve();want=sys.argv[2:];res={}
for key,row in S.products().items():
    if (want and not any(w.lower() in key.lower() for w in want)) or not (out/key/'shape.npz').exists():continue
    d=np.load(out/key/'shape.npz');v,f=d['v'],d['f'];raw,al=align(v,f)
    dims=row['row'].get('dims') or row['row']['dimensions'];dims=np.array([dims[k] for k in ('widthMm','depthMm','heightMm')],float)
    span=np.ptp(raw,axis=0);low,high=raw.min(0),raw.max(0);scale=dims/span;rel=scale/np.median(scale)
    w=(raw-[(low[0]+high[0])/2,(low[1]+high[1])/2,low[2]])*scale
    photo,_=normalized_foreground(Image.open(out/key/'cut.png'),1024);t=time.time()
    pose=fit_mesh(photo,w,f,azimuth_limit=180,prefer_near=True);sec=time.time()-t
    # same shape with one uniform scale: tells whether the listed size or the shape disagrees with the photo
    u=(raw-[(low[0]+high[0])/2,(low[1]+high[1])/2,low[2]])*np.median(scale)
    t=time.time();pose2=fit_mesh(photo,u,f,azimuth_limit=180,prefer_near=True)
    pick=lambda p:dict(accepted=p['accepted'],reason=p['reason'],iou=round(p.get('fullMeshSilhouetteIoU') or p.get('metrics',{}).get('iou') or p.get('silhouetteIoU') or 0,3),az=round(p.get('azimuthDegrees',0)),el=round(p.get('elevationDegrees',0)))
    res[key]=dict(ratioToListed=rel.round(3).tolist(),aligned=bool(al.get('applied')),listed=pick(pose),uniform=pick(pose2),seconds=round(sec,1),renders=pose.get('renders'));print(key,json.dumps(res[key]),flush=True)
    T=[]
    for p,verts in ((pose,w),(pose2,u)):
        cam=p.get('camera') or p.get('rejectedCamera')
        im=np.uint8(photo[:,:,:3]*255).copy();im[photo[:,:,3]<.5]=255
        if cam is not None:
            xy,_=project(verts,cam);m=silhouette(xy,f.astype(np.int64),1024);e=m^np.roll(m,2,0)|m^np.roll(m,2,1);im[e]=[255,0,0]
        T.append(Image.fromarray(im).resize((420,420)))
    s=Image.new('RGB',(840,420));s.paste(T[0],(0,0));s.paste(T[1],(420,0));s.save(out/key/'camera.png')
(out/'camera.json').write_text(json.dumps(res,ensure_ascii=False,indent=1),encoding='utf-8')
