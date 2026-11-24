"""Bounded actual-triangle silhouette registration; geometric agreement is not appearance verification."""
import time
import numpy as np

# ADR-039: a fixed IoU limit rejects thin furniture (a tabletop edge, turned legs) whose outline matches to a pixel,
# because a small outline error is a large share of a thin shape. The limit drops by the area share that a
# 0.5-px (at the 192-px search size) outline error covers, never below IOU_FLOOR_MIN.
IOU_TOLERANCE_PX=.5
IOU_FLOOR_MIN=.7
def iou_floor(mask,base):
    from scipy.ndimage import binary_erosion
    mask=np.asarray(mask,bool);area=int(mask.sum())
    if area==0:return base
    perimeter=int(np.sum(mask&~binary_erosion(mask)))
    tolerance=IOU_TOLERANCE_PX*mask.shape[0]/192
    return float(np.clip(base-perimeter*tolerance/area,IOU_FLOOR_MIN,base))
from numba import njit
from scipy.ndimage import binary_erosion,binary_fill_holes,distance_transform_edt

@njit(cache=True)
def silhouette(xy,faces,size):
    mask=np.zeros((size,size),np.uint8)
    for tri in faces:
        a,b,c=xy[tri[0]],xy[tri[1]],xy[tri[2]]
        den=(b[1]-c[1])*(a[0]-c[0])+(c[0]-b[0])*(a[1]-c[1])
        if abs(den)<1e-10:continue
        xmin=max(0,int(np.floor(min(a[0],b[0],c[0]))));xmax=min(size-1,int(np.ceil(max(a[0],b[0],c[0]))))
        ymin=max(0,int(np.floor(min(a[1],b[1],c[1]))));ymax=min(size-1,int(np.ceil(max(a[1],b[1],c[1]))))
        for y in range(ymin,ymax+1):
            for x in range(xmin,xmax+1):
                wa=((b[1]-c[1])*(x-c[0])+(c[0]-b[0])*(y-c[1]))/den
                wb=((c[1]-a[1])*(x-c[0])+(a[0]-c[0])*(y-c[1]))/den
                if wa>=0 and wb>=0 and wa+wb<=1:mask[y,x]=1
    return mask.astype(np.bool_)

def mask_metrics(predicted,target):
    union=np.sum(predicted|target)
    if not union or not predicted.any() or not target.any():return dict(iou=0.,meanBoundary=1e6,p95Boundary=1e6,openingRetention=0.)
    a=predicted&~binary_erosion(predicted);b=target&~binary_erosion(target)
    distances=np.r_[distance_transform_edt(~b)[a],distance_transform_edt(~a)[b]]
    holes=binary_fill_holes(target)&~target
    retention=float(np.mean(~predicted[holes])) if holes.sum()>=max(8,target.sum()*.005) else 1.
    return dict(iou=float(np.sum(predicted&target)/union),meanBoundary=float(np.mean(np.minimum(distances,12))),
                p95Boundary=float(np.quantile(distances,.95)),openingRetention=retention)

def fit_mesh(photo,vertices,faces,*,max_renders=800,max_seconds=60,boundary_limits=(1.5,4)):
    """boundary_limits: (mean, p95) at the 192-px search size. Shape refinement passes a wider limit,
    because its purpose is to remove exactly the outline disagreement that the strict limit rejects."""
    from PIL import Image
    from photo_camera import camera_for,project
    started=time.perf_counter()
    rejected=lambda reason,**extra:{'accepted':False,'reason':reason,'method':'actual-triangle-silhouette','photoAlignmentConfidence':'unconfirmed',**extra}
    vertices=np.asarray(vertices,dtype=np.float64);faces=np.asarray(faces)
    if vertices.ndim!=2 or vertices.shape[1]!=3 or not np.isfinite(vertices).all() or faces.ndim!=2 or faces.shape[1]!=3 or len(faces)==0 or faces.min()<0 or faces.max()>=len(vertices):return rejected('invalid-mesh')
    if not np.issubdtype(faces.dtype,np.integer):return rejected('invalid-mesh-indices')
    span=np.ptp(vertices,axis=0)
    if span.min()<=1e-6 or len(faces)>100000:return rejected('invalid-mesh-envelope')
    image=np.asarray(photo)
    if image.ndim!=3 or image.shape[2]!=4 or image.shape[0]!=image.shape[1] or not np.isfinite(image).all():return rejected('invalid-photo')
    original_size=image.shape[0]
    full_mask=image[:,:,3]>.8
    ys,xs=np.where(full_mask)
    if len(xs)<500:return rejected('insufficient-foreground')
    if xs.min()<2 or ys.min()<2 or xs.max()>=original_size-2 or ys.max()>=original_size-2:return rejected('clipped-foreground')
    # Warm-up is excluded from the per-photo fitting budget.
    silhouette(np.array([[1.,1.],[4.,1.],[1.,4.]]),np.array([[0,1,2]],dtype=np.int64),8)
    began=time.perf_counter();renders=0;best_seen=[]
    height=span[2];v=vertices/height;f=faces.astype(np.int64)
    search_v,search_f=v,f
    if len(f)>8000:
        try:
            import fast_simplification
            search_v,search_f=fast_simplification.simplify(v,f,target_count=8000)
        except ImportError:return rejected('mesh-camera-search-backend-unavailable')
    masks={};extents={};target_dist={}
    for size in (128,192):
        mask=np.asarray(Image.fromarray(np.uint8(full_mask)*255).resize((size,size),Image.Resampling.NEAREST))>127
        yy,xx=np.where(mask);masks[size]=mask
        extents[size]=np.array([xx.min(),yy.min(),xx.max(),yy.max()],float)
        target_dist[size]=distance_transform_edt(~(mask&~binary_erosion(mask)))
    lower=np.array([-60,0,-8,np.log(max(3.,np.linalg.norm(np.ptp(v,axis=0))*.65)),.85,-6.4,-6.4])
    upper=np.array([60,45,8,np.log(40),1.15,6.4,6.4])
    if lower[3]>=upper[3]:return rejected('extreme-mesh-proportions')
    class Budget(Exception):pass
    def evaluate(parameters,size):
        nonlocal renders
        if renders>=max_renders or time.perf_counter()-began>=max_seconds:raise Budget()
        renders+=1
        try:
            p=np.asarray(parameters).copy();p[5:]*=size/128
            camera=camera_for(p,v,extents[size])
            xy,depth=project(search_v,camera)
            if not np.isfinite(xy).all() or depth.min()<=.05:return 10.,None,None
            pred=silhouette(xy,search_f,size)
            target=masks[size];iou=float(np.sum(pred&target)/max(1,np.sum(pred|target)))
            # Symmetric boundary distance includes the openings between legs.
            a=pred&~binary_erosion(pred);b=target&~binary_erosion(target)
            if not a.any():return 10.,None,None
            chamfer=(np.minimum(target_dist[size][a],12).mean()+np.minimum(distance_transform_edt(~a)[b],12).mean())/2
            score=1-iou+.012*chamfer
            return score,camera,pred
        except (ValueError,FloatingPointError,OverflowError):return 10.,None,None
    candidates=[];exhausted=False
    try:
        for az in (-60,-40,-20,0,20,40,60):
            for el in (5,20,40):
                for distance in (6,25):
                    p=np.clip([az,el,0,np.log(distance),1.,0,0],lower,upper)
                    score,_,_=evaluate(p,128);candidates.append((score,p))
        candidates.sort(key=lambda x:x[0])
        # Keep distinct pose basins rather than four nearly identical seeds.
        seeds=[]
        for row in candidates:
            if all(abs(row[1][0]-x[1][0])>15 or abs(row[1][1]-x[1][1])>12 for x in seeds):seeds.append(row)
            if len(seeds)==4:break
        for score,p in seeds:
            for step in (np.array([10,8,3,.4,.04,2,2]),np.array([4,3,1,.15,.015,1,1]),np.array([1.5,1,.4,.06,.006,.4,.4])):
                for _ in range(3):
                    changed=False
                    for axis in range(7):
                        for sign in (-1,1):
                            q=p.copy();q[axis]+=sign*step[axis];q=np.clip(q,lower,upper)
                            trial,_,_=evaluate(q,128)
                            if trial+1e-7<score:score,p=trial,q;changed=True
                    if not changed:break
            best_seen.append((score,p.copy()))
        # Fine masks resolve slender legs that can be only one or two pixels at 128.
        refined=[]
        for _,p in sorted(best_seen,key=lambda row:row[0]):
            score,_,_=evaluate(p,192)
            for step in (np.array([1.,1.,.3,.04,.008,.35,.35]),np.array([.35,.35,.15,.02,.003,.15,.15])):
                for _ in range(2):
                    changed=False
                    for axis in range(7):
                        for sign in (-1,1):
                            q=p.copy();q[axis]+=sign*step[axis];q=np.clip(q,lower,upper)
                            trial,_,_=evaluate(q,192)
                            if trial+1e-7<score:score,p=trial,q;changed=True
                    if not changed:break
            refined.append((score,p.copy()))
        best_seen=refined
    except Budget:exhausted=True
    if not best_seen:return rejected('mesh-camera-budget-exhausted',renders=renders,seconds=time.perf_counter()-began)
    best_seen.sort(key=lambda x:x[0]);verified=[]
    # Verification renders are reserved, bounded separately, after search stops.
    for _,p in best_seen:
        q=p.copy();q[5:]*=192/128
        camera=camera_for(q,v,extents[192]);xy,depth=project(v,camera)
        if depth.min()<=.05:continue
        pred=silhouette(xy,f,192);metrics=mask_metrics(pred,masks[192])
        verified.append((metrics,p,camera))
    if not verified:return rejected('mesh-camera-verification-failed')
    verified.sort(key=lambda x:(-x[0]['iou'],x[0]['meanBoundary']));metrics,p,camera=verified[0]
    report=dict(method='actual-triangle-silhouette',orientationSource='selected-photo-view-and-generated-mesh',
        fitResolution=192,metrics=metrics,renders=renders,seconds=time.perf_counter()-began,searchExhausted=exhausted,
        azimuthDegrees=float(p[0]),elevationDegrees=float(p[1]),rollDegrees=float(p[2]),parameters=p.tolist())
    if metrics['iou']<iou_floor(masks[192],.88) or metrics['meanBoundary']>boundary_limits[0] or metrics['p95Boundary']>boundary_limits[1] or metrics['openingRetention']<.8:return rejected('actual-mesh-silhouette-disagreement',**report)
    for other,pose,_ in verified[1:]:
        if abs(pose[0]-p[0])>20 and other['iou']>=metrics['iou']-.01 and other['meanBoundary']<=metrics['meanBoundary']+.25:
            return rejected('ambiguous-photo-alignment',**report)
    camera['focal']*=original_size/192;camera['center']=(np.array(camera['center'])*original_size/192).tolist()
    camera['target']=(np.array(camera['target'])*height).tolist();camera['distance']*=height
    # Check the full mesh at input resolution, not only the search proxy.
    xy,depth=project(vertices,camera);full=silhouette(xy,f,original_size)
    full_iou=float(np.sum(full&full_mask)/max(1,np.sum(full|full_mask)));report['fullMeshSilhouetteIoU']=full_iou
    report['iouFloor']=iou_floor(full_mask,.84)
    if full_iou<=report['iouFloor']:return rejected('full-mesh-silhouette-disagreement',**report)
    return dict(accepted=True,reason='actual-mesh-silhouette-agrees',photoAlignmentConfidence='geometric-registration-only',camera=camera,**report)
