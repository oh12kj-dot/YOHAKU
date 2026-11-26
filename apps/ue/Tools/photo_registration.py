"""Refines a registered camera with the lines inside the photo (drawer joints, frames, seams) and the outline together
(ADR-043 section 11 B). The outline search alone stops at a coarse size, which left those lines a percent or more off.

Only the camera moves, so straight photographed lines stay straight and no seam opens between faces."""
import numpy as np
from scipy.ndimage import gaussian_filter,map_coordinates,binary_dilation,median_filter

REACHES=((36,4.5),(22,3.),(12,1.8),(7,1.3))   # search distance and blur, px of a 1024 photo: coarse to fine
ROUNDS=2                       # the visible lines are drawn again from the refined camera
ORIENTATION=.8                 # |cos| between the two line directions
EDGE_SHARE=.12                 # a line is at least this share of the image's strong lines
MAX_POINTS=8000
GRAIN=.009                     # share of the object's photo size: narrower marks of the generated colour are grain, not lines
SHADE=.55                      # weight of a change of facing against a change of colour
# Looseness of the starting camera: turn (radians), distance (log), focal length (log), shift (share of the object's size).
LOOSE=np.array([.12,.12,.06,.5,.08,.04,.04])
PRIOR=.004
POOR=3.;STARTS=((2.,1.5),(2.,3.),(8.,3.));BETTER=.93;CLEARLY=.8   # remaining distance (px) worth another try; elevation, distance
GAIN=.97                       # the remaining distance must fall below this share
MISS=20.                       # px: a line with no photographed line near it
OUTLINE_LOSS=.004              # outline overlap that may be given up for it
OUTLINE_GAIN=.006              # or the outline agrees this much better and the lines no worse

def _edges(layers,sigma):
    """Strength and direction across the lines of an image with one or more layers (largest joint change)."""
    xx=yy=xy=0.
    for layer in layers:
        gy,gx=np.gradient(gaussian_filter(layer,sigma));xx=xx+gx*gx;yy=yy+gy*gy;xy=xy+gx*gy
    half=(xx-yy)/2;root=np.hypot(half,xy);angle=.5*np.arctan2(xy,half);return np.sqrt(np.maximum((xx+yy)/2+root,0)),np.cos(angle),np.sin(angle)

def _thin(m,nx,ny,allowed,strong):
    yy,xx=np.mgrid[0:m.shape[0],0:m.shape[1]].astype(np.float32)
    a=map_coordinates(m,[yy+ny,xx+nx],order=1,mode='nearest');b=map_coordinates(m,[yy-ny,xx-nx],order=1,mode='nearest')
    return (m>=a)&(m>b)&allowed&(m>strong*EDGE_SHARE)

def rendered(v,triangles,camera,shape,colour_at,high=None):
    """(layers, points) of the surface in the photo's camera: images whose changes are its lines, and its 3D point per pixel
    (NaN outside). colour_at(points) -> Nx3. The lines are those of the generator's own fine surface (`high` vertices,
    faces) and the borders of its colours; its grain is not a line."""
    from photo_camera import project
    from multiview_texture import _face_buffer
    def view(points,faces):
        points=np.asarray(points,float);faces=np.ascontiguousarray(faces,np.int64);xy,z=project(points,camera)
        return points,faces,xy,z,_face_buffer(np.ascontiguousarray(np.column_stack([xy,1/z]),np.float64),faces,int(shape[0]),int(shape[1]))
    v,triangles,xy,z,ids=view(v,triangles);hit=ids>=0;points=np.full((*shape[:2],3),np.nan)
    if hit.sum()<2000:return None,points
    py,px=np.where(hit);t=triangles[ids[hit]];a,b,c=xy[t[:,0]],xy[t[:,1]],xy[t[:,2]]
    den=(b[:,1]-c[:,1])*(a[:,0]-c[:,0])+(c[:,0]-b[:,0])*(a[:,1]-c[:,1]);wa=((b[:,1]-c[:,1])*(px-c[:,0])+(c[:,0]-b[:,0])*(py-c[:,1]))/den;wb=((c[:,1]-a[:,1])*(px-c[:,0])+(a[:,0]-c[:,0])*(py-c[:,1]))/den
    k=np.column_stack([wa,wb,1-wa-wb])/z[t];k/=k.sum(1,keepdims=True);p=np.einsum('ij,ijk->ik',k,v[t]);points[hit]=p
    size=float(max(np.ptp(px),np.ptp(py)));wide=max(3,int(GRAIN*size))|1;layers=[];colour=colour_at(p)
    for j in range(3):
        image=np.ones(shape[:2]);image[hit]=colour[:,j];layers.append(median_filter(image,wide))
    hv,hf,_,_,hid=view(*(high if high is not None else (v,triangles)));ok=hid>=0;q=hf[hid[ok]];m=np.cross(hv[q[:,1]]-hv[q[:,0]],hv[q[:,2]]-hv[q[:,0]]);m/=np.maximum(np.linalg.norm(m,axis=1,keepdims=True),1e-12)
    eye=np.array(camera['target'])+np.array(camera['normal'])*camera['distance'];m*=np.where(np.sum(m*(eye-hv[q[:,0]]),axis=1)<0,-1,1)[:,None]
    fine=np.zeros((*shape[:2],3));fine[ok]=m
    return layers+[median_filter(fine[:,:,j],3)*SHADE for j in range(3)],points

def moved(camera,p,size):
    """Camera changed by p: rotation about its target (3), log distance with the size kept, log focal length, shift (2)."""
    angle=float(np.linalg.norm(p[:3]));M=np.array([camera['right'],camera['up'],camera['normal']],float)
    if angle>1e-12:
        x,y,z=np.array(p[:3])/angle;K=np.array([[0,-z,y],[z,0,-x],[-y,x,0]]);M=(np.eye(3)+np.sin(angle)*K+(1-np.cos(angle))*(K@K))@M
    out=dict(camera);far=float(np.exp(p[3]));out.update(right=M[0].tolist(),up=M[1].tolist(),normal=M[2].tolist(),distance=float(camera['distance']*far),focal=float(camera['focal']*far*np.exp(p[4])),center=[float(camera['center'][0]+p[5]*size),float(camera['center'][1]+p[6]*size)])
    return out

def _lines(layers,points,sigma,unit):
    mask=np.isfinite(points[:,:,0]);near=binary_dilation(mask,iterations=2);m,nx,ny=_edges(layers,sigma*unit);strong=float(np.quantile(m[mask],.98));thin=_thin(m,nx,ny,near,strong)
    # An outline pixel may lie just outside the surface: take its nearest surface point.
    from scipy.ndimage import distance_transform_edt
    far,index=distance_transform_edt(~mask,return_indices=True);thin&=far<=2;y,x=np.where(thin)
    if len(y)>MAX_POINTS:
        k=np.random.default_rng(0).permutation(len(y))[:MAX_POINTS];y,x=y[k],x[k]
    weight=np.minimum(m[y,x]/strong,1);iy,ix=index[0][y,x],index[1][y,x]
    return points[iy,ix],np.column_stack([x-ix,y-iy]).astype(float),np.column_stack([nx[y,x],ny[y,x]]),weight

def _photo_lines(photo,sigma,unit):
    alpha=photo[:,:,3];m,x,y=_edges([photo[:,:,k]*alpha+(1-alpha) for k in range(3)],sigma*unit);return m,x,y,float(np.quantile(m[binary_dilation(alpha>.5,iterations=2)],.98))

def _measure(lines,camera,seen,reach):
    """Signed distance from each drawn line to the photographed line across it, and that line's strength (0: none)."""
    from photo_camera import project
    P,offset,n,_=lines;m,ex,ey,strong=seen;xy=project(P,camera)[0]+offset;steps=np.arange(-int(reach),int(reach)+1.)
    X=xy[:,:1]+n[:,:1]*steps;Y=xy[:,1:]+n[:,1:]*steps
    value=map_coordinates(m,[Y,X],order=1,mode='constant')/max(strong,1e-9);same=np.abs(map_coordinates(ex,[Y,X],order=0,mode='constant')*n[:,:1]+map_coordinates(ey,[Y,X],order=0,mode='constant')*n[:,1:])
    score=np.minimum(value,1)*(same>ORIENTATION)*(value>EDGE_SHARE)*np.exp(-(steps/(reach*.7))**2);best=score.argmax(1);return steps[best],score[np.arange(len(P)),best]

def remaining(lines,camera,seen,unit):
    d,found=_measure(lines,camera,seen,MISS*unit);w=lines[3];return float(np.sum(np.where(found>0,np.abs(d),MISS*unit)*w)/max(w.sum(),1e-9)/unit)

def _search(photo,camera,draw,seen,first,size,unit,start_level):
    """Seven camera numbers that bring the drawn lines onto the photographed ones, from coarse to fine."""
    from photo_camera import project
    total=np.zeros(7)
    for turn in range(ROUNDS):
        drawn=first if turn==0 else draw(moved(camera,total,size))
        if drawn[0] is None:break
        for reach,sigma in REACHES[start_level+turn:]:
            lines=_lines(*drawn,sigma,unit)
            for _ in range(3):
                here=moved(camera,total,size);d,found=_measure(lines,here,seen[sigma],reach*unit);ok=found>0
                if ok.sum()<100:break
                P,offset,n,w=[a[ok] for a in lines];base=project(P,here)[0];J=np.empty((len(P),7))
                for k in range(7):
                    step=np.zeros(7);step[k]=LOOSE[k]*.01;J[:,k]=np.sum((project(P,moved(camera,total+step,size))[0]-base)*n,axis=1)/step[k]
                target=d[ok];delta=np.zeros(7)
                for _ in range(5):
                    r=J@delta-target;weight=w*found[ok]/(1+(r/max(1.5*unit,reach*unit*.2))**2)**2
                    H=(J*weight[:,None]).T@J;lam=PRIOR*weight.sum()*(unit*10)**2/LOOSE**2
                    delta=np.linalg.solve(H+np.diag(lam),J.T@(weight*target)-lam*total)
                total=total+np.clip(delta,-LOOSE,LOOSE)
    return np.clip(total,-2*LOOSE,2*LOOSE)

def halved(camera,factor=.5):
    """The same view in an image of another size (pixel centres kept)."""
    return dict(camera,focal=float(camera['focal']*factor),center=[float((c+.5)*factor-.5) for c in camera['center']])

def refine(photo,camera,draw,elsewhere=False):
    """(camera, report) at half the photo's size. draw(camera,shape) -> rendered(...). The camera is returned unchanged when its
    lines do not agree better or the outline agrees less."""
    h,w=photo.shape[:2];small=photo[:h//2*2,:w//2*2].reshape(h//2,2,w//2,2,-1).mean((1,3));render=lambda c:draw(c,small.shape[:2]);own=halved(camera)
    result,report=_refine(small,own,render)
    # A front can have the same outline from a high, far camera (a top stretched into view) and from eye height. The lines
    # inside tell, but only from near by: also start lower and nearer.
    if elsewhere and report.get('after',report.get('before',0.))>POOR:
        after=report.get('after',report.get('before'));outline=report.get('outlineAfter',report.get('outlineBefore'));lines=after
        for elevation,far in STARTS:
            start=_placed(own,small,render,elevation,far)
            if start is None:continue
            other,found=_refine(small,start,render);found_after=found.get('after',found.get('before'));found_outline=found.get('outlineAfter',found.get('outlineBefore'))
            if found_after is None or found_outline is None or found_after>=after*BETTER or found_outline<outline-OUTLINE_LOSS*(3 if found_after<CLEARLY*lines else 1):continue
            result,after=other,found_after;report=dict({k:x for k,x in report.items() if k!='reason'},after=round(found_after,2),outlineAfter=round(found_outline,4),startedFrom=[elevation,far],applied=True)
    return (halved(result,2.) if report['applied'] else camera),report

CLOSER_OUTLINE=.003            # lines about as close: the outline that agrees this much better decides
def better_registration(found,current):
    """Whether a registration report (`after`, `outlineAfter`) agrees with the photo better than another: clearly closer
    lines without a worse outline, or about as close lines with a clearly better outline."""
    value=lambda r,k:r.get(k+'After',r.get(k+'Before')) if k=='outline' else r.get('after',r.get('before'))
    a,b,oa,ob=value(found,'lines'),value(current,'lines'),value(found,'outline'),value(current,'outline')
    if None in (a,b,oa,ob):return False
    return (a<b*BETTER and oa>=ob-OUTLINE_LOSS) or (a<b/BETTER and oa>ob+CLOSER_OUTLINE)

def _placed(camera,photo,render,elevation,far):
    """The camera's view from another elevation (degrees) and distance (object sizes), the object where the photo has it."""
    points=render(camera)[1];q=points[np.isfinite(points[:,:,0])]
    if not len(q):return None
    size=float(np.ptp(q,axis=0).max());lift=np.radians(elevation)-np.arcsin(np.clip(camera['normal'][2],-1,1))
    moved_to=moved(camera,np.r_[np.array(camera['right'])*lift,np.log(far*size/camera['distance']),0,0,0],1.)
    for _ in range(2):
        shown=np.isfinite(render(moved_to)[1][:,:,0])
        if not shown.any():return None
        box=lambda m:(lambda y,x:np.array([[x.min(),y.min()],[x.max()+1,y.max()+1]],float))(*np.where(m));a,b=box(shown),box(photo[:,:,3]>.8);k=float(np.max(b[1]-b[0])/np.max(a[1]-a[0]))
        c=np.array(moved_to['center']);middle=(a[0]+a[1])/2;moved_to=dict(moved_to,focal=moved_to['focal']*k,center=((b[0]+b[1])/2+(c-middle)*k).tolist())
    return moved_to

def _refine(photo,camera,draw):
    first=draw(camera)
    if first[0] is None:return camera,dict(applied=False,reason='object-not-in-view')
    shown=np.isfinite(first[1][:,:,0]);ys,xs=np.where(shown);size=float(max(np.ptp(xs),np.ptp(ys)));unit=size/900.;foreground=photo[:,:,3]>.8
    seen={s:_photo_lines(photo,s,unit) for _,s in REACHES};check=REACHES[2][1]
    overlap=lambda m:float((m&foreground).sum()/max(1,(m|foreground).sum()))
    lines=_lines(*first,check,unit)
    if len(lines[0])<150:return camera,dict(applied=False,reason='too-few-lines')
    start=remaining(lines,camera,seen[check],unit);outline=overlap(shown);best=None;tried=[]
    for level in (0,2):          # a wide search first; when that loses its way, only close lines
        total=_search(photo,camera,draw,seen,first,size,unit,level);result=moved(camera,total,size);drawn=draw(result)
        if drawn[0] is None:continue
        # Judged on the lines drawn from each camera itself: both must explain the photo, the new one clearly better.
        after=remaining(_lines(*drawn,check,unit),result,seen[check],unit);iou=overlap(np.isfinite(drawn[1][:,:,0]));good=(after<start*GAIN and iou>=outline-OUTLINE_LOSS) or (after<=start and iou>=outline+OUTLINE_GAIN);tried.append(round(after,2))
        if good:
            best=dict(before=round(start,2),after=round(after,2),outlineBefore=round(outline,4),outlineAfter=round(iou,4),turnDegrees=round(float(np.degrees(np.linalg.norm(total[:3]))),2),distanceFactor=round(float(np.exp(total[3])),3),sizeFactor=round(float(np.exp(total[4])),3),shift=np.round(total[5:],4).tolist());break
    if best is None:return camera,dict(applied=False,reason='no-clear-gain',before=round(start,2),outlineBefore=round(outline,4),tried=tried)
    return result,dict(best,applied=True)
