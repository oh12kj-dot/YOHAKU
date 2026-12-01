"""Bounded actual-triangle silhouette registration; geometric agreement is not appearance verification."""
import os,time
from concurrent.futures import ThreadPoolExecutor
import numpy as np
SEARCH_THREADS=max(2,min(8,(os.cpu_count() or 4)//2))

# ADR-039: a fixed IoU limit rejects thin furniture (a tabletop edge, turned legs) whose outline matches to a pixel,
# because a small outline error is a large share of a thin shape. The limit drops by the area share that a
# 0.5-px (at the 192-px search size) outline error covers, never below IOU_FLOOR_MIN.
IOU_TOLERANCE_PX=.5
IOU_FLOOR_MIN=.7
OUTER_IOU=.93;GAP_SHARE=.003
TURN_STEP=20.         # degrees: poses whose turns differ less are one basin (the seeds are kept 20 degrees apart)
ELEVATION_APART=5.;ALTERNATIVES=2
def iou_floor(mask,base):
    from scipy.ndimage import binary_erosion
    mask=np.asarray(mask,bool);area=int(mask.sum())
    if area==0:return base
    perimeter=int(np.sum(mask&~binary_erosion(mask)))
    tolerance=IOU_TOLERANCE_PX*mask.shape[0]/192
    return float(np.clip(base-perimeter*tolerance/area,IOU_FLOOR_MIN,base))
from numba import njit
from scipy.ndimage import binary_erosion,binary_fill_holes,distance_transform_edt

@njit(nogil=True,cache=True)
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

@njit(nogil=True,cache=True)
def _squared_distance(source):
    # Exact squared Euclidean distance to the true pixels (Felzenszwalb), columns then rows.
    h,w=source.shape;big=1e9;g=np.empty((h,w),np.float64)
    for x in range(w):
        last=-big
        for y in range(h):
            if source[y,x]:last=float(y)
            g[y,x]=y-last
        last=big
        for y in range(h-1,-1,-1):
            if source[y,x]:last=float(y)
            d=min(g[y,x],last-y);g[y,x]=d*d if d<1e4 else big
    out=np.empty((h,w),np.float64);vertex=np.empty(w,np.int64);edge=np.empty(w+1,np.float64)
    for y in range(h):
        k=0;vertex[0]=0;edge[0]=-big*4;edge[1]=big*4
        for q in range(1,w):
            while True:
                p=vertex[k];cross=((g[y,q]+q*q)-(g[y,p]+p*p))/(2.*(q-p))
                if cross<=edge[k] and k>0:k-=1
                else:break
            k+=1;vertex[k]=q;edge[k]=cross;edge[k+1]=big*4
        k=0
        for q in range(w):
            while edge[k+1]<q:k+=1
            out[y,q]=(q-vertex[k])**2+g[y,vertex[k]]
    return out

@njit(nogil=True,cache=True)
def _compare(mask,target,target_dist,target_edge,reach):
    """IoU and the mean of both outline distances (capped at reach) of a rendered mask against the photo mask."""
    h,w=mask.shape;both=0;either=0;edge=np.zeros((h,w),np.bool_);total=0.;count=0
    for y in range(h):
        for x in range(w):
            m=mask[y,x];t=target[y,x]
            if m and t:both+=1
            if m or t:either+=1
            if m and (y==0 or x==0 or y==h-1 or x==w-1 or not (mask[y-1,x] and mask[y+1,x] and mask[y,x-1] and mask[y,x+1])):
                edge[y,x]=True;total+=min(target_dist[y,x],reach);count+=1
    if count==0 or either==0:return 0.,1e6
    back=_squared_distance(edge);other=0.;n=0
    for y in range(h):
        for x in range(w):
            if target_edge[y,x]:other+=min(np.sqrt(back[y,x]),reach);n+=1
    return both/either,(total/count+other/max(n,1))/2

def mask_metrics(predicted,target):
    union=np.sum(predicted|target)
    if not union or not predicted.any() or not target.any():return dict(iou=0.,meanBoundary=1e6,p95Boundary=1e6,openingRetention=0.)
    a=predicted&~binary_erosion(predicted);b=target&~binary_erosion(target)
    distances=np.r_[distance_transform_edt(~b)[a],distance_transform_edt(~a)[b]]
    # Openings are compared without their one-pixel rim, which an outline error within the boundary limits covers
    # (TRON: a frame leg's opening is four pixels wide at the search size).
    holes=binary_erosion(binary_fill_holes(target)&~target)
    retention=float(np.mean(~predicted[holes])) if holes.sum()>=max(8,target.sum()*.002) else 1.
    return dict(iou=float(np.sum(predicted&target)/union),meanBoundary=float(np.mean(np.minimum(distances,12))),
                p95Boundary=float(np.quantile(distances,.95)),openingRetention=retention)

def near_alternatives(verified,turn):
    """Poses after the chosen first one (`verified[0]`) whose outline is as good and whose turn is in the same basin, but
    whose elevation differs: a front fits about as well from eye height and from above, and only its inner lines tell."""
    first=verified[0];rows=[r for r in verified[1:] if turn(r)<turn(first)+TURN_STEP and abs(r[1][1]-first[1][1])>ELEVATION_APART]
    return sorted(rows,key=lambda r:(-r[0]['iou'],r[0]['meanBoundary']))[:ALTERNATIVES]

def fit_mesh(photo,vertices,faces,*,max_renders=9000,max_seconds=60,azimuth_limit=75,prefer_near=False,accept_outer=False,boundary_limits=(1.5,4),search_basins=12):
    """azimuth_limit 180 searches every side; prefer_near then settles near-equal poses by the smaller turn.
    accept_outer also takes a pose whose outer outline agrees while openings (slats, thin frames) differ, and says so.
    boundary_limits: (mean, p95) at the 192-px search size. Shape refinement passes a wider limit,
    because its purpose is to remove exactly the outline disagreement that the strict limit rejects.
    Smaller search_basins bounds the work of alternate-view checks. A timed-out search still verifies its best poses."""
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
    masks={};extents={};target_dist={};target_edge={}
    for size in (128,192):
        mask=np.asarray(Image.fromarray(np.uint8(full_mask)*255).resize((size,size),Image.Resampling.NEAREST))>127
        yy,xx=np.where(mask);masks[size]=mask
        extents[size]=np.array([xx.min(),yy.min(),xx.max(),yy.max()],float)
        target_edge[size]=mask&~binary_erosion(mask);target_dist[size]=distance_transform_edt(~target_edge[size])
    # ADR-043: phone photos of owned furniture are taken from about one furniture length away and from standing height.
    lower=np.array([-azimuth_limit-(30 if azimuth_limit>=180 else 0),-5,-8,np.log(max(1.2,np.linalg.norm(np.ptp(v,axis=0))*.65)),.85,-6.4,-6.4])
    upper=np.array([azimuth_limit+(30 if azimuth_limit>=180 else 0),75,8,np.log(40),1.15,6.4,6.4])
    if lower[3]>=upper[3]:return rejected('extreme-mesh-proportions')
    class Budget(Exception):pass
    def evaluate(parameters,size,reach=12,weight=.012):
        nonlocal renders
        if renders>=max_renders or time.perf_counter()-began>=max_seconds:raise Budget()
        renders+=1
        try:
            p=np.asarray(parameters).copy();p[5:]*=size/128
            camera=camera_for(p,v,extents[size])
            xy,depth=project(search_v,camera)
            if not np.isfinite(xy).all() or depth.min()<=.05:return 10.,None,None
            pred=silhouette(xy,search_f,size)
            # Symmetric boundary distance includes the openings between legs.
            iou,chamfer=_compare(pred,masks[size],target_dist[size],target_edge[size],float(reach))
            if chamfer>1e5:return 10.,None,None
            score=1-iou+weight*chamfer
            return score,camera,pred
        except (ValueError,FloatingPointError,OverflowError):return 10.,None,None
    candidates=[];exhausted=False
    try:
        grid=[np.clip([az,el,0,np.log(distance),1.,0,0],lower,upper)
              for az in np.arange(-azimuth_limit,azimuth_limit+(azimuth_limit<180),15 if azimuth_limit<180 else 12)
              for el in (2,9,18,30,50) for distance in (2,4,8,25)]
        # Thin legs overlap little until nearly right, so the first pass follows the outline distance.
        with ThreadPoolExecutor(SEARCH_THREADS) as pool:
            candidates.extend(zip(pool.map(lambda p:evaluate(p,128,30,.03)[0],grid),grid))
        candidates.sort(key=lambda x:x[0])
        # Keep distinct pose basins rather than four nearly identical seeds.
        seeds=[]
        for row in candidates:
            if all(abs((row[1][0]-x[1][0]+180)%360-180)>20 or abs(row[1][1]-x[1][1])>8 for x in seeds):seeds.append(row)
            if len(seeds)==search_basins:break
        # Simplex refinement: the parameters are strongly coupled (distance, elevation and scale trade against each
        # other), which one-parameter-at-a-time steps could not follow.
        from scipy.optimize import minimize
        spread=np.array([8,6,1.5,.3,.03,1.5,1.5])
        def refine(p,size,scale,evaluations,*weights):
            simplex=np.vstack([p]+[np.clip(p+np.eye(7)[k]*spread[k]*scale*(1 if p[k]+spread[k]*scale<upper[k] else -1),lower,upper) for k in range(7)])
            r=minimize(lambda q:evaluate(np.clip(q,lower,upper),size,*weights)[0],p,method='Nelder-Mead',options=dict(initial_simplex=simplex,maxfev=evaluations,xatol=1e-3,fatol=1e-5,adaptive=True))
            return float(r.fun),np.clip(r.x,lower,upper)
        with ThreadPoolExecutor(SEARCH_THREADS) as pool:
            best_seen.extend(pool.map(lambda row:refine(refine(row[1],128,1.,120,30,.03)[1],128,.6,200),seeds))
            best_seen.sort(key=lambda row:row[0])
            # Fine masks resolve slender legs that can be only one or two pixels at 128.
            fine_basins=min(4,max(1,search_basins//2))
            refined=list(pool.map(lambda row:refine(refine(row[1],192,.35,260)[1],192,.12,200),best_seen[:fine_basins]))
        best_seen=refined
    except Budget:
        exhausted=True
        if not best_seen:best_seen=sorted(candidates,key=lambda row:row[0])[:search_basins]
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
    verified.sort(key=lambda x:(-x[0]['iou'],x[0]['meanBoundary']))
    turn=lambda row:abs((row[1][0]+180)%360-180)
    if prefer_near:
        verified=sorted([r for r in verified if r[0]['iou']>=verified[0][0]['iou']-.012],key=turn)
    metrics,p,camera=verified[0]
    report=dict(method='actual-triangle-silhouette',orientationSource='selected-photo-view-and-generated-mesh',
        fitResolution=192,metrics=metrics,renders=renders,seconds=time.perf_counter()-began,searchExhausted=exhausted,
        azimuthDegrees=float(p[0]),elevationDegrees=float(p[1]),rollDegrees=float(p[2]),parameters=p.tolist())
    outer=None
    if accept_outer:
        q=p.copy();q[5:]*=192/128;xy,_=project(v,camera);outer=mask_metrics(binary_fill_holes(silhouette(xy,f,192)),binary_fill_holes(masks[192]));report['outerMetrics']=outer
    outer_agrees=outer is not None and outer['iou']>=OUTER_IOU and outer['meanBoundary']<=boundary_limits[0] and outer['p95Boundary']<=boundary_limits[1]
    if not outer_agrees and (metrics['iou']<iou_floor(masks[192],.88) or metrics['meanBoundary']>boundary_limits[0] or metrics['p95Boundary']>boundary_limits[1] or metrics['openingRetention']<.8):camera['focal']*=original_size/192;camera['center']=(np.array(camera['center'])*original_size/192).tolist();camera['target']=(np.array(camera['target'])*height).tolist();camera['distance']*=height;return rejected('actual-mesh-silhouette-disagreement',rejectedCamera=camera,**report)
    def world(camera):
        return dict(camera,focal=camera['focal']*original_size/192,center=(np.array(camera['center'])*original_size/192).tolist(),
            target=(np.array(camera['target'])*height).tolist(),distance=camera['distance']*height)
    near=[world(c) for _,_,c in near_alternatives(verified,turn)] if prefer_near else []
    if near:report['nearPoses']=near
    rivals=[(pose,c) for other,pose,c in verified[1:] if abs((pose[0]-p[0]+180)%360-180)>20 and other['iou']>=metrics['iou']-.015 and other['meanBoundary']<=metrics['meanBoundary']+.4]
    if rivals and not prefer_near:
        return rejected('ambiguous-photo-alignment',alternatives=[world(camera)]+[world(c) for _,c in rivals],
            alternativeAzimuths=[float(p[0])]+[float(q[0]) for q,_ in rivals],**report)
    camera['focal']*=original_size/192;camera['center']=(np.array(camera['center'])*original_size/192).tolist()
    camera['target']=(np.array(camera['target'])*height).tolist();camera['distance']*=height
    # Check the full mesh at input resolution, not only the search proxy.
    xy,depth=project(vertices,camera);full=silhouette(xy,f,original_size)
    full_iou=float(np.sum(full&full_mask)/max(1,np.sum(full|full_mask)));report['fullMeshSilhouetteIoU']=full_iou
    report['iouFloor']=iou_floor(full_mask,.84)
    # Narrow gaps (slats) vanish at the search size: compare them at the photo's own resolution, without their rim.
    gaps=binary_erosion(binary_fill_holes(full_mask)&~full_mask,iterations=max(1,original_size//512))
    report['gapRetention']=float(np.mean(~full[gaps])) if gaps.sum()>=full_mask.sum()*GAP_SHARE else 1.
    if metrics['openingRetention']<.8 or report['gapRetention']<.6:report['openingsDiffer']=True
    if full_iou<=report['iouFloor'] and not (outer_agrees and full_iou>.7):return rejected('full-mesh-silhouette-disagreement',**report)
    return dict(accepted=True,reason='actual-mesh-silhouette-agrees',photoAlignmentConfidence='geometric-registration-only',camera=camera,**report)
