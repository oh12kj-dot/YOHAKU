"""Fit a structured-part spec to photo silhouettes (ADR-028). CPU only, bounded, deterministic.

Cameras come from mesh_photo_camera.fit_mesh on the current spec mesh. With a pose fixed,
camera_for re-frames each candidate mesh, so discrete template options and millimetre
values can be compared by outline agreement in milliseconds per render.
"""
import copy,itertools,time
import numpy as np
from scipy.ndimage import binary_erosion,distance_transform_edt
from structured_parts import build,SpecError,TOP_SHAPES

FRAMES={'front':0,'left':90,'back':180,'right':270}
RES=192
def rotate(v,deg):
    a=np.deg2rad(deg);c,s=np.cos(a),np.sin(a)
    return v@np.array([[c,-s,0],[s,c,0],[0,0,1]]).T

class Target:
    def __init__(self,photo,frames,ident=''):
        from PIL import Image
        mask=np.asarray(photo)[:,:,3]>.8
        self.mask=np.asarray(Image.fromarray(np.uint8(mask)*255).resize((RES,RES),Image.Resampling.NEAREST))>127
        yy,xx=np.where(self.mask);self.extent=np.array([xx.min(),yy.min(),xx.max(),yy.max()],float)
        self.boundary_distance=distance_transform_edt(~(self.mask&~binary_erosion(self.mask)))
        self.photo=photo;self.frames=frames;self.id=ident;self.pose=None

def _score(target,v,f):
    from photo_camera import camera_for,project
    from mesh_photo_camera import silhouette
    frame,parameters=target.pose
    w=rotate(v,FRAMES[frame]);h=np.ptp(w[:,2]);w=w/h
    q=np.asarray(parameters,float).copy();q[5:]*=RES/128
    try:camera=camera_for(q,w,target.extent)
    except ValueError:return 10.,0.
    xy,depth=project(w,camera)
    if depth.min()<=.05 or not np.isfinite(xy).all():return 10.,0.
    pred=silhouette(xy,f.astype(np.int64),RES)
    union=np.sum(pred|target.mask);iou=float(np.sum(pred&target.mask)/max(1,union))
    edge=pred&~binary_erosion(pred)
    if not edge.any():return 10.,0.
    chamfer=(np.minimum(target.boundary_distance[edge],12).mean()+np.minimum(distance_transform_edt(~edge)[target.mask&~binary_erosion(target.mask)],12).mean())/2
    return 1-iou+.012*chamfer,iou

def pose_targets(targets,v,f,max_seconds=15):
    from mesh_photo_camera import fit_mesh
    for t in targets:
        best=None
        for frame in t.frames:
            r=fit_mesh(t.photo,rotate(v,FRAMES[frame]),f,max_seconds=max_seconds)
            if 'parameters' not in r:continue
            iou=r['metrics']['iou']
            if best is None or iou>best[0]:best=(iou,frame,r['parameters'])
        t.pose=(best[1],best[2]) if best else None
    return [t for t in targets if t.pose]

def total(spec,size,targets):
    try:v,f,_,_=build(spec,size)
    except (SpecError,KeyError,TypeError):return 99.,[]
    rows=[_score(t,v,f) for t in targets]
    return float(np.mean([r[0] for r in rows])),[r[1] for r in rows]

def discrete_variants(spec,size):
    if spec['category']=='cabinet':
        from structured_reading import defaults
        d=defaults('cabinet',size)
        for base,stretch in [('legs',False),('legs',True),('plinth',False),('feet',False),('none',False)]:
            s=copy.deepcopy(spec);b=d[base]
            s['base'].update(type=base,stretcher=stretch,heightMm=b['heightMm'],legThicknessMm=b['legThicknessMm'],legInsetMm=b['legInsetMm'])
            yield s
    else:
        for shape,support,apron in itertools.product(TOP_SHAPES,('four-legs','pedestal','two-panels','panel-and-column'),(0.,80.)):
            if support=='panel-and-column' and shape not in ('d-left','d-right'):continue
            s=copy.deepcopy(spec);s['top']['shape']=shape;s['support']['type']=support;s['apronHeightMm']=apron
            s['top']['cornerRadiusMm']=min(size[0],size[1])*.1 if shape=='rounded' else 0.
            yield s

def continuous_axes(spec,size):
    W,D,H=size
    if spec['category']=='cabinet':
        axes=[(('top','thicknessMm'),5,80,6.),(('top','overhangMm'),0,min(W,D)/6,8.)]
        if spec['base']['type']!='none':axes=[(('base','heightMm'),5,H*.45,20.),(('base','legThicknessMm'),8,min(W,D)/4,8.),(('base','legInsetMm'),0,min(W,D)/4,15.)]+axes
        return axes
    axes=[(('top','thicknessMm'),8,120,8.),(('support','insetMm'),0,min(W,D)/3,20.)]
    if spec['support']['type']=='panel-and-column' or spec['support']['type']=='pedestal':axes.append((('support','columnDiameterMm'),40,min(W,D)*.8,40.))
    if spec['support']['type']!='pedestal':axes.append((('support','legThicknessMm'),15,min(W,D)/2,12.))
    if spec['apronHeightMm']>0:axes.append((('apronHeightMm',),10,H*.3,20.))
    return axes

def _get(s,path):
    for k in path[:-1]:s=s[k]
    return s[path[-1]]
def _set(s,path,value):
    for k in path[:-1]:s=s[k]
    s[path[-1]]=float(value)

def fit(spec,size,targets,max_seconds=45):
    """Returns (fitted spec, report). Targets without a camera pose are dropped."""
    began=time.perf_counter();report=dict(rounds=[])
    v,f,_,_=build(spec,size)
    posed=pose_targets(targets,v,f)
    if not posed:raise ValueError('no photo could be registered to the template')
    best=spec
    for round_index in range(2):
        scored=sorted(((total(s,size,posed)[0],i,s) for i,s in enumerate(discrete_variants(best,size))),key=lambda x:(x[0],x[1]))
        report['rounds'].append([dict(score=sc,variant=_describe(s)) for sc,_,s in scored[:5]])
        best=scored[0][2]
        if round_index==0:
            v,f,_,_=build(best,size);posed=pose_targets(posed,v,f)
    score,_=total(best,size,posed)
    for step_scale in (1.,.4,.15):
        for path,lo,hi,step in continuous_axes(best,size):
            if time.perf_counter()-began>max_seconds:break
            for sign in (-1,1):
                for _ in range(6):
                    trial=copy.deepcopy(best);value=min(hi,max(lo,_get(trial,path)+sign*step*step_scale));_set(trial,path,value)
                    s,_=total(trial,size,posed)
                    if s+1e-6<score:score,best=s,trial
                    else:break
    final,ious=total(best,size,posed)
    report.update(score=final,ious=dict(zip([t.id for t in posed],ious)),seconds=time.perf_counter()-began,posed=[(t.id,t.pose[0]) for t in posed])
    return best,report

def _describe(s):
    if s['category']=='cabinet':return dict(base=s['base']['type'],stretcher=s['base']['stretcher'])
    return dict(top=s['top']['shape'],support=s['support']['type'],apron=s['apronHeightMm'])
