"""Corrections bounded by registered photo pixels and the model's own depth."""
import numpy as np
from scipy import ndimage as nd


def repeated_slots(alpha):
    foreground=alpha>.5
    labels,count=nd.label(nd.binary_fill_holes(foreground)&~foreground)
    boxes=[]
    scale=max(alpha.shape)/1024
    for i,box in enumerate(nd.find_objects(labels,count),1):
        y,x=box
        h,w=y.stop-y.start,x.stop-x.start
        if not (3*scale<=w<=18*scale and h>=6*w and np.mean(labels[box]==i)>=.6):continue
        boxes.append((x.start,y.start,x.stop,y.stop))
    retained=[]
    for box in boxes:
        x,y,r,b=box
        band=sorted((v for v in boxes if abs(v[1]-y)<=8*scale and abs(v[3]-b)<=8*scale),key=lambda v:v[0])
        if len(band)<4:continue
        steps=np.diff([(v[0]+v[2])/2 for v in band]);step=np.median(steps)
        if step>=2*(r-x) and np.mean(abs(steps-step)<step*.2)>=.7:retained.append(box)
    return retained[:32]


def ray_depths(screen,depth,faces,x,y):
    tri=screen[faces]
    inside=np.all(tri.min(axis=1)<=[x,y],axis=1)&np.all(tri.max(axis=1)>=[x,y],axis=1)
    ids=faces[inside];a,b,c=screen[ids].transpose(1,0,2)
    ab=b-a;ac=c-a;delta=np.array([x,y])-a
    cross=lambda p,q:p[:,0]*q[:,1]-p[:,1]*q[:,0]
    denominator=cross(ab,ac);nonzero=abs(denominator)>1e-10
    denom=np.where(nonzero,denominator,1.)
    u=cross(delta,ac)/denom;v=cross(ab,delta)/denom
    keep=nonzero&(u>=-1e-8)&(v>=-1e-8)&(u+v<=1+1e-8)
    weights=np.column_stack((1-u[keep]-v[keep],u[keep],v[keep]))
    return np.unique(np.round(1/np.sum(weights/depth[ids[keep]],axis=1),7))


def slot_passages(vertices,faces,camera,photo):
    from photo_camera import project
    screen,depth=project(vertices,camera)
    size=float(np.ptp(vertices,axis=0).max());cuts=[]
    for box in repeated_slots(photo[:,:,3]):
        x,y,r,b=box
        probes=[((x+r)/2,y+(b-y)*f) for f in (.15,.5,.85)]
        crossings=[ray_depths(screen,depth,faces,u,v) for u,v in probes]
        # All three rays must cross just one shallow slab. A later wall is a different component.
        if any(len(c)!=2 for c in crossings):continue
        near,far=np.array(crossings).T
        thickness=far-near
        if np.min(thickness)<.002*size or np.max(thickness)>.12*size or np.ptp(thickness)>.035*size:continue
        margin=.004*size
        cuts.append((box,float(near.min()-margin),float(far.max()+margin),probes))
    return cuts


def split_touching_sheets(vertices,faces):
    """Pair oppositely oriented half-edges at touching sheets without moving any point."""
    from scipy.optimize import linear_sum_assignment
    from scipy.sparse import coo_matrix,csgraph
    tails=faces.ravel();heads=faces[:,[1,2,0]].ravel()
    edges=np.minimum(tails,heads).astype(np.int64)*len(vertices)+np.maximum(tails,heads)
    order=np.argsort(edges,kind='stable');starts=np.r_[0,np.flatnonzero(np.diff(edges[order]))+1,len(order)]
    counts=np.diff(starts)
    if (counts%2).any():return vertices,faces
    typical=starts[:-1][counts==2];left=order[typical];right=order[typical+1]
    if np.any(tails[left]!=heads[right]):return vertices,faces
    if (counts>2).any():
        a,b,c=vertices[faces].transpose(1,0,2);normals=np.cross(b-a,c-a)
        normals/=np.maximum(np.linalg.norm(normals,axis=1,keepdims=True),1e-15)
        extra_l=[];extra_r=[]
        for start,count in zip(starts[:-1][counts>2],counts[counts>2]):
            half=order[start:start+count];forward=tails[half]<heads[half];a,b=half[forward],half[~forward]
            if len(a)!=len(b):return vertices,faces
            i,j=linear_sum_assignment(-(normals[a//3]@normals[b//3].T));extra_l.extend(a[i]);extra_r.extend(b[j])
        left=np.r_[left,extra_l];right=np.r_[right,extra_r]
    successor=lambda h:h-h%3+(h+1)%3
    u=np.r_[left,successor(left)];w=np.r_[successor(right),right]
    graph=coo_matrix((np.ones(len(u),np.uint8),(u,w)),shape=(len(tails),len(tails))).tocsr()
    count,labels=csgraph.connected_components(graph,directed=False)
    new_vertices=np.empty((count,3));new_vertices[labels]=vertices[tails]
    return new_vertices,labels.reshape(-1,3)


def remove_slabs(low,high,camera,photo,max_faces):
    """Cut only a measured, shallow obstruction; keep both meshes on any failed invariant."""
    from photo_camera import project
    v,f=low
    cuts=slot_passages(v,f,camera,photo)
    if not cuts:return low,high,dict(applied=False,slots=0)
    try:
        import manifold3d as solid
    except ImportError:
        return low,high,dict(applied=False,slots=len(cuts),reason='boolean-backend-unavailable')
    from scipy.spatial import ConvexHull
    def make(vertices,faces):
        mesh=solid.Mesh64(np.ascontiguousarray(vertices,np.float64),np.ascontiguousarray(faces,np.uint64))
        return solid.Manifold(mesh)
    right,up,normal=(np.asarray(camera[k]) for k in ('right','up','normal'))
    eye=np.asarray(camera['target'])+normal*camera['distance'];cx,cy=camera['center'];focal=camera['focal']
    def cutter(box,near,far):
        x,y,r,b=box
        points=np.array([eye+z*(-normal+right*(u-cx)/focal+up*(cy-w)/focal)
                         for z in (near,far) for u,w in ((x-.25,y-.25),(r-.75,y-.25),(r-.75,b-.75),(x-.25,b-.75))])
        hull=ConvexHull(points);tri=hull.simplices.copy()
        a,c,d=points[tri].transpose(1,0,2)
        backward=(np.cross(c-a,d-a)*hull.equations[:,:3]).sum(axis=1)<0
        tri[backward]=tri[backward,::-1]
        return make(points,tri)
    chisels=solid.Manifold.compose([cutter(box,n,z) for box,n,z,_ in cuts])
    output=[]
    for verts,faces in (low,high):
        source=make(verts,faces)
        if source.is_empty():source=make(*split_touching_sheets(verts,faces))
        if source.is_empty():return low,high,dict(applied=False,slots=len(cuts),reason='non-manifold-source')
        model=source-chisels
        if model.is_empty() or not .97*source.volume()<model.volume()<source.volume():
            return low,high,dict(applied=False,slots=len(cuts),reason='invalid-cut-volume')
        mesh=model.to_mesh64();new_v=np.asarray(mesh.vert_properties)[:,:3];new_f=np.asarray(mesh.tri_verts,dtype=np.int64)
        if not output and len(new_f)>max_faces:
            import fast_simplification
            new_v,new_f=fast_simplification.simplify(new_v.copy(order='C'),new_f.copy(order='C'),target_count=max_faces,agg=6)
            if make(new_v,new_f).is_empty():return low,high,dict(applied=False,slots=len(cuts),reason='simplified-cut-not-closed')
        envelope=np.array([verts.min(axis=0),verts.max(axis=0)]);new_envelope=np.array([new_v.min(axis=0),new_v.max(axis=0)])
        if not np.allclose(envelope,new_envelope,rtol=0,atol=np.ptp(verts,axis=0).max()*.0001):
            return low,high,dict(applied=False,slots=len(cuts),reason='cut-changed-envelope')
        output.append((new_v,new_f))
    if len(output[0][1])>max_faces:return low,high,dict(applied=False,slots=len(cuts),reason='face-budget')
    screen,depth=project(output[0][0],camera)
    opened=sum(all(len(ray_depths(screen,depth,output[0][1],x,y))==0 for x,y in probes) for *_,probes in cuts)
    if opened!=len(cuts):return low,high,dict(applied=False,slots=len(cuts),reason='passage-obstructed')
    from mesh_photo_camera import silhouette
    old_screen,_=project(v,camera)
    before=silhouette(old_screen,f.astype(np.int64),len(photo))
    after=silhouette(screen,output[0][1].astype(np.int64),len(photo))
    outside=np.ones(before.shape,bool)
    for (x,y,r,b),*rest in cuts:outside[max(0,y-2):b+2,max(0,x-2):r+2]=False
    if np.count_nonzero((before^after)&outside)>.002*np.count_nonzero(before):
        return low,high,dict(applied=False,slots=len(cuts),reason='cut-changed-outer-silhouette')
    return output[0],output[1],dict(applied=True,slots=opened)


def ghost_hardware(photo,inverse_depth):
    """Photo-only bright neutral hardware near (but off) a modeled raised part."""
    from scipy.ndimage import grey_closing
    alpha=photo[:,:,3]>.8;rgb=photo[:,:,:3];hit=np.isfinite(inverse_depth)&(inverse_depth>0)
    result=np.zeros(alpha.shape,bool)
    if not np.any(hit):return result
    depth=np.where(hit,1/np.where(hit,inverse_depth,1),np.median(1/inverse_depth[hit]));unit=np.median(depth[hit])
    scale=max(1,photo.shape[0]//512)
    relief=(grey_closing(depth,size=(21*scale,9*scale))-depth)/unit
    protrudes=(relief>.004)&hit&nd.binary_erosion(alpha,iterations=15*scale)
    neutral=(rgb.max(2)-rgb.min(2)<.11)&(rgb.min(2)>.53)&alpha&hit
    labels,count=nd.label(neutral)
    for i,box in enumerate(nd.find_objects(labels,count),1):
        y,x=box;h,w=y.stop-y.start,x.stop-x.start
        if not 5*scale<=w<=100*scale or not 2*scale<=h<=9*scale or w<3*h:continue
        region=labels[box]==i
        if region.mean()<.55 or protrudes[box][region].mean()>.08:continue
        ring=(slice(max(0,y.start-18*scale),min(alpha.shape[0],y.stop+18*scale)),x)
        support=protrudes[ring]
        if np.mean(support.any(axis=0))<.55:continue
        surrounding=rgb[ring][~neutral[ring]&alpha[ring]]
        if len(surrounding)<20 or np.median(np.ptp(surrounding,axis=1))<.15:continue
        result[box]|=region
    return nd.binary_dilation(result,iterations=scale)&~protrudes
