"""Project distinct real photos onto visible surfaces of one reconstructed mesh."""
import numpy as np
from PIL import Image
from scipy.ndimage import distance_transform_edt,map_coordinates,gaussian_filter
from texture_baker import raster_positions
from numba import njit

CAMERAS={'front':([0,1,0],[1,0,0]),'left':([-1,0,0],[0,1,0]),'back':([0,-1,0],[-1,0,0]),'right':([1,0,0],[0,-1,0])}
MATERIAL_WARNING='写真の貼付位置は未確認のため、表面色は掲載写真の前景から推定しています。'

def foreground_material(photo):
    """A color estimate has no spatial photo correspondence or texture contribution."""
    values=np.asarray(photo)[np.asarray(photo)[:,:,3]>.8,:3]
    if len(values)<500:raise ValueError('Insufficient foreground for material estimate')
    light=values@np.array([.2126,.7152,.0722])
    middle=values[(light>=np.quantile(light,.2))&(light<=np.quantile(light,.8))]
    color=np.median(middle,axis=0)
    if not np.isfinite(color).all():raise ValueError('Invalid foreground color')
    return color

def view_dependent_light(primary_ratio, alternate_ratio, primary_colour, alternate_colour):
    """A bright excursion must disappear in another registered view of the same material."""
    a=detail_luminance(primary_ratio);b=detail_luminance(alternate_ratio)
    chroma=lambda colour:colour/np.maximum(colour.sum(1,keepdims=True),.05)
    same=np.linalg.norm(chroma(primary_colour)-chroma(alternate_colour),axis=1)<.09
    return same&(a>1.18)&(b>=.93)&(b<=1.10)&(a-b>.16)

TEXTURE_ONLY_RIM_PX=6
EXTRA_MAX_DELTA_E=15.   # other-angle photo vs shape-input photos, overall foreground colour (same finish: 1-11)
EXTRA_EDGE_SIGMA=2.     # px; other-angle photos: edges between faces, above grain scale
EXTRA_EDGE_FACTOR=4.    # an edge is this many times the photo's median gradient
EXTRA_EDGE_PX=3
EXTRA_MIN_FACING=.5     # other-angle photos: faces seen at least 30 degrees from edge-on
EXTRA_DETAIL_SCALE=.025  # other-angle photos: detail finer than this share of the object's size
OCCLUSION_JUMP=.02      # depth step, share of the scene depth, that marks one object passing in front of another
OCCLUSION_EDGE_PX=8
PHOTO_FEATHER=.008     # share of the object's photo size over which a photo fades out toward its outline
GRAZE_MIN_FACING=.05    # ~3 degrees: below this a surface spans too few photo pixels
GRAZE_RAMP=.08
DETAIL_MODE='photo-colour-detail-v2'
DETAIL_SCALE=.12
def facing_weights(camera,v,triangles,vertex_normals,shape):
    """Per pixel, how much the surface seen there faces each of the six axis directions (soft, H,W,6). Light differs
    between faces (a table's apron lies in its top's shadow), so it is divided out face by face, not across edges."""
    from photo_camera import project
    xy,depth=project(v,camera);ids=_face_buffer(np.ascontiguousarray(np.column_stack([xy,1/depth]),np.float64),np.ascontiguousarray(triangles,np.int64),int(shape[0]),int(shape[1]))
    n=vertex_normals[np.asarray(triangles)].mean(1);n/=np.maximum(np.linalg.norm(n,axis=1,keepdims=True),1e-9)
    w=np.concatenate([np.maximum(n,0),np.maximum(-n,0)],axis=1)**3;w/=np.maximum(w.sum(1,keepdims=True),1e-9)
    out=np.zeros((*shape,6),np.float32);out[ids>=0]=w[ids[ids>=0]]
    # Outline pixels the mesh misses by a little take the weights of the nearest covered pixel.
    near=distance_transform_edt(ids<0,return_distances=False,return_indices=True);return out[near[0],near[1]]

@njit(cache=False)
def _face_buffer(p,triangles,height,width):
    z=np.full((height,width),-np.inf);ids=np.full((height,width),-1,np.int64)
    for t in range(len(triangles)):
        a=p[triangles[t,0]];b=p[triangles[t,1]];c=p[triangles[t,2]]
        xmin=max(0,int(min(a[0],b[0],c[0])));xmax=min(width-1,int(np.ceil(max(a[0],b[0],c[0]))))
        ymin=max(0,int(min(a[1],b[1],c[1])));ymax=min(height-1,int(np.ceil(max(a[1],b[1],c[1]))))
        if xmin>xmax or ymin>ymax:continue
        den=(b[1]-c[1])*(a[0]-c[0])+(c[0]-b[0])*(a[1]-c[1])
        if abs(den)<1e-9:continue
        for y in range(ymin,ymax+1):
            for x in range(xmin,xmax+1):
                wa=((b[1]-c[1])*(x-c[0])+(c[0]-b[0])*(y-c[1]))/den;wb=((c[1]-a[1])*(x-c[0])+(a[0]-c[0])*(y-c[1]))/den;wc=1-wa-wb
                if wa>=0 and wb>=0 and wc>=0:
                    d=wa*a[2]+wb*b[2]+wc*c[2]
                    if d>z[y,x]:z[y,x]=d;ids[y,x]=t
    return ids

MIRROR_REACH=.008;MIRROR_NORMAL=.8
def mirror_sources(positions,normals,source,wanted,axis,size):
    """For unseen texels, the photographed texel at the mirrored place of the same surface: (wanted indices, source indices).
    The shape itself decides: without a matching mirrored surface (an arm on one side only) nothing is copied."""
    from scipy.spatial import cKDTree
    s=np.flatnonzero(source.ravel());t=np.flatnonzero(wanted.ravel())
    if len(s)<500 or not len(t):return t[:0],t[:0]
    p=positions.reshape(-1,3);n=normals.reshape(-1,3);flip=np.ones(3);flip[axis]=-1
    keep=s[::max(1,len(s)//600000)]
    distance,near=cKDTree(p[keep]).query(p[t]*flip,workers=-1,distance_upper_bound=MIRROR_REACH*size)
    ok=np.isfinite(distance);ok[ok]&=np.sum(n[t[ok]]*flip*n[keep[near[ok]]],axis=1)>MIRROR_NORMAL
    return t[ok],keep[near[ok]]

OTHER_TONE=2.5;BORDER_PX=6
LIGHT_REDUCTION=8       # light is smooth: its average is computed on a smaller copy of the photo
CAST_SHADOW_SCALE=.04;CAST_SHADOW_SHARE=.5      # half of the shade at this scale (edges of cast shadows) is taken out too
BOARD_STEPS=(.012,.02,.03,.045,.06)
def thin_boards(positions,normals,valid,wanted,size):
    """True for texels (flat indices) whose surface has its opposite face close behind it."""
    from scipy.spatial import cKDTree
    p=positions.reshape(-1,3);n=normals.reshape(-1,3);all_=np.flatnonzero(valid.ravel());all_=all_[::max(1,len(all_)//400000)];tree=cKDTree(p[all_]);thin=np.zeros(len(wanted),bool)
    for step in BOARD_STEPS:
        todo=np.flatnonzero(~thin)
        if not len(todo):break
        distance,near=tree.query(p[wanted[todo]]-n[wanted[todo]]*step*size,workers=-1,distance_upper_bound=.008*size);ok=np.isfinite(distance)
        ok[ok]&=np.sum(n[wanted[todo[ok]]]*n[all_[near[ok]]],axis=1)<-.8;thin[todo[ok]]=True
    # One board is one board: the part of it behind a mattress belongs to it too.
    if thin.any() and not thin.all():
        rest=np.flatnonzero(~thin);known=wanted[thin];known=known[::max(1,len(known)//100000)]
        distance,near=cKDTree(p[known]).query(p[wanted[rest]],workers=-1,distance_upper_bound=.2*size);ok=np.isfinite(distance)
        ok[ok]&=(np.sum(n[wanted[rest[ok]]]*n[known[near[ok]]],axis=1)>.9)&(np.abs(np.sum((p[wanted[rest[ok]]]-p[known[near[ok]]])*n[known[near[ok]]],axis=1))<.01*size);thin[rest[ok]]=True
    return thin

def photo_detail(photo,scale=None,groups=None):
    """Multiplicative per-channel detail (H,W,3): grain, creases, seams and, with a wider scale, board/hide
    colour variation. Variation wider than `scale` x object size is treated as lighting and divided out.
    The silhouette rim never contributes. groups: soft per-pixel shares (H,W,K) of surfaces whose light is averaged
    separately (by facing and material), so a tabletop does not darken its apron and wood does not tint white cloth."""
    alpha=photo[:,:,3];fg=alpha>.8;rgb=photo[:,:,:3]
    ys,xs=np.where(fg);size=max(np.ptp(xs),np.ptp(ys));sigma=max(4.,size*(DETAIL_SCALE if scale is None else scale))
    if groups is None:
        weight=np.maximum(gaussian_filter(fg.astype(np.float32),sigma),1e-3)
        low=np.stack([gaussian_filter(rgb[:,:,k]*fg,sigma)/weight for k in range(3)],-1)
        ratio=np.clip(rgb/np.maximum(low,.02),.4,1.8)
    else:
        from scipy.ndimage import median_filter
        q=LIGHT_REDUCTION;h,w=fg.shape;small=lambda a:a[:h//q*q,:w//q*q].reshape(h//q,q,w//q,q).mean((1,3))
        coords=np.meshgrid(np.clip((np.arange(h)+.5)/q-.5,0,h//q-1),np.clip((np.arange(w)+.5)/q-.5,0,w//q-1),indexing='ij')
        def spread(values,share,width):
            """Smooth level of the group's own pixels. A running median ignores thin dark frames, seams and shadow lines,
            which an average would smear into a halo beside them (white panels in a metal frame)."""
            area=small(share);own=area>.25
            if own.sum()<12:return np.zeros((h,w),np.float32),np.zeros((h,w),bool)
            level=small(values*share)/np.maximum(area,1e-4);near=distance_transform_edt(~own,return_distances=False,return_indices=True);level=level[near[0],near[1]]
            level=gaussian_filter(median_filter(level,size=max(3,int(width/q*1.6)|1),mode='nearest'),width/q*.5)
            return map_coordinates(level,coords,order=1),map_coordinates(gaussian_filter(own.astype(np.float32),2),coords,order=1)>.02
        low=np.zeros_like(rgb);total=np.zeros((h,w,1),np.float32)
        # The border between two materials is registered to a few pixels: the wood just across it must not colour the
        # light of a cloth. Each material's light is read from its inside.
        from scipy.ndimage import minimum_filter
        inside=[minimum_filter(groups[:,:,k:k+6].sum(2),size=2*BORDER_PX+1)>.95 for k in range(0,groups.shape[2],6)] if groups.shape[2]>6 else [np.ones((h,w),bool)]
        for j in range(groups.shape[2]):
            share=groups[:,:,j]*fg
            if share.sum()<200:continue
            core=share*inside[j//6]
            if core.sum()>max(200,.3*share.sum()):share=core
            tone=rgb@np.array([.2126,.7152,.0722],np.float32);middle_tone=np.median(tone[share>.5]) if (share>.5).sum()>200 else None
            # Not the shade of a seam, and not the pale frame beside a dark cloth a few pixels across the border (FUMI).
            if middle_tone is not None:share=share*(tone>.55*middle_tone)*(tone<OTHER_TONE*middle_tone)
            parts=[spread(rgb[:,:,k],share,sigma) for k in range(3)];take=(groups[:,:,j]*parts[0][1])[:,:,None]
            low+=np.stack([p[0] for p in parts],-1)*take;total+=take
        low=np.where(total>1e-3,low/np.maximum(total,1e-3),rgb)
        ratio=np.clip(rgb/np.maximum(low,.02),.4,1.8)
        light=np.log(np.maximum(ratio@np.array([.2126,.7152,.0722],np.float32),.05));middle=np.zeros((h,w),np.float32);share_sum=np.zeros((h,w),np.float32)
        for j in range(groups.shape[2]):
            share=groups[:,:,j]*fg
            if share.sum()<200:continue
            # A frame or handle is not a shadow.
            m,known=spread(light,share*(np.abs(light)<.4),max(3.,size*CAST_SHADOW_SCALE));middle+=m*groups[:,:,j]*known;share_sum+=groups[:,:,j]*known
        middle/=np.maximum(share_sum,1e-3)
        ratio=np.clip(ratio*np.exp(-CAST_SHADOW_SHARE*middle)[:,:,None],.4,1.5)
    inner=distance_transform_edt(fg);fade=np.clip((inner-3)/6,0,1)[:,:,None]
    return np.where(fg[:,:,None],1+(ratio-1)*fade,1.).astype(np.float32)

MATERIAL_SOFTNESS=12.
def light_groups(photo,faces,material_plan):
    """Facing shares split by the photographed material (colour direction only, so shade does not change the group)."""
    from multiview_photos import srgb_to_lab
    means=srgb_to_lab(np.array([s['meanRgb'] for s in material_plan['samples']],np.float64))
    if len(means)<2:return faces
    lab=srgb_to_lab(gaussian_filter(photo[:,:,:3],(1,1,0)).reshape(-1,3).astype(np.float64));weight=np.array([.25,1,1]) if max(np.linalg.norm(a[1:]-b[1:]) for a in means for b in means)>=MATERIAL_SOFTNESS else np.array([1.,1,1])
    distance=np.linalg.norm((lab[:,None,:]-means[None])*weight,axis=2);share=np.exp(-((distance-distance.min(1,keepdims=True))/MATERIAL_SOFTNESS)**2*4);share/=share.sum(1,keepdims=True)
    share=share.reshape(*photo.shape[:2],-1).astype(np.float32)
    return np.concatenate([faces*share[:,:,k:k+1] for k in range(share.shape[2])],axis=2)

def photo_local_colour(photo):
    """Foreground colour averaged over ~1.5% of the object: identifies the photographed material locally
    (a black leg stays black) without texture or crease shading."""
    fg=photo[:,:,3]>.8;ys,xs=np.where(fg);sigma=max(2.,max(np.ptp(xs),np.ptp(ys))*.015)
    weight=np.maximum(gaussian_filter(fg.astype(np.float32),sigma),1e-3)
    return np.stack([gaussian_filter(photo[:,:,k]*fg,sigma)/weight for k in range(3)],-1).astype(np.float32)

def detail_luminance(detail):
    return detail@np.array([.2126,.7152,.0722],np.float32)

MAIN_BOUNDARY=(2.5,6.)      # the listed size stretches the generated shape by a few percent
PATTERN_FINE=.004;PATTERN_WIDE=.03   # share of the object's photo size
TWIN_IOU=.03;PATTERN_MIN_TEXELS=1500;PATTERN_AGREES=.15;PATTERN_MARGIN=.1
def photo_pattern(photo):
    """Grain, knots, joints and fittings at a scale a registration error of a few pixels does not destroy."""
    fg=photo[:,:,3]>.8;ys,xs=np.where(fg);size=max(np.ptp(xs),np.ptp(ys));light=photo[:,:,:3]@np.array([.2126,.7152,.0722],np.float32)
    def smooth(sigma):
        weight=np.maximum(gaussian_filter(fg.astype(np.float32),sigma),1e-3);return gaussian_filter(light*fg,sigma)/weight
    return np.where(fg,smooth(max(1.,size*PATTERN_FINE))/np.maximum(smooth(size*PATTERN_WIDE),.02)-1,0).astype(np.float32)

def choose_by_pattern(scores):
    """Index of the pose whose photographed pattern agrees with the shape photo; None when nothing decides.
    A score of None means the pose shows no surface the shape photo shows (its back)."""
    known=sorted([(value,i) for i,value in enumerate(scores) if value is not None],reverse=True)
    unseen=[i for i,value in enumerate(scores) if value is None]
    if known and known[0][0]>=PATTERN_AGREES and (len(known)==1 or known[0][0]-known[1][0]>=PATTERN_MARGIN):return known[0][1]
    if known and known[0][0]<PATTERN_AGREES/2 and len(unseen)==1:return unseen[0]
    return None

def depth_buffer(px,py,depth,triangles,shape,perspective):
    projected_vertices=np.ascontiguousarray(np.column_stack((px,py,1/depth if perspective else depth)),np.float64)
    return _depth_buffer(projected_vertices,np.ascontiguousarray(triangles,np.int64),int(shape[0]),int(shape[1]))

@njit(cache=False)
def _depth_buffer(projected_vertices,triangles,height,width):
    # Same rule as the former NumPy loop: inclusive barycentric test on integer pixel centres, max depth wins.
    zbuffer=np.full((height,width),-np.inf,np.float32)
    for t in range(len(triangles)):
        a=projected_vertices[triangles[t,0]];b=projected_vertices[triangles[t,1]];c=projected_vertices[triangles[t,2]]
        xmin=max(0,int(min(a[0],b[0],c[0])));xmax=min(width-1,int(np.ceil(max(a[0],b[0],c[0]))))
        ymin=max(0,int(min(a[1],b[1],c[1])));ymax=min(height-1,int(np.ceil(max(a[1],b[1],c[1]))))
        if xmin>xmax or ymin>ymax:continue
        den=(b[1]-c[1])*(a[0]-c[0])+(c[0]-b[0])*(a[1]-c[1])
        if abs(den)<1e-9:continue
        for y in range(ymin,ymax+1):
            for x in range(xmin,xmax+1):
                wa=((b[1]-c[1])*(x-c[0])+(c[0]-b[0])*(y-c[1]))/den
                wb=((c[1]-a[1])*(x-c[0])+(a[0]-c[0])*(y-c[1]))/den;wc=1-wa-wb
                if wa>=0 and wb>=0 and wc>=0:
                    z=wa*a[2]+wb*b[2]+wc*c[2]
                    if z>zbuffer[y,x]:zbuffer[y,x]=z
    return zbuffer

def _depth_buffer_reference(px,py,depth,triangles,shape,perspective):
    zbuffer=np.full(shape,-np.inf,np.float32)
    projected_vertices=np.column_stack((px,py,1/depth if perspective else depth))
    for tri in triangles:
        a,b,c=projected_vertices[tri]
        xmin=max(0,int(min(a[0],b[0],c[0])));xmax=min(shape[1]-1,int(np.ceil(max(a[0],b[0],c[0]))))
        ymin=max(0,int(min(a[1],b[1],c[1])));ymax=min(shape[0]-1,int(np.ceil(max(a[1],b[1],c[1]))))
        if xmin>xmax or ymin>ymax:continue
        y,x=np.mgrid[ymin:ymax+1,xmin:xmax+1]
        den=(b[1]-c[1])*(a[0]-c[0])+(c[0]-b[0])*(a[1]-c[1])
        if abs(den)<1e-9:continue
        wa=((b[1]-c[1])*(x-c[0])+(c[0]-b[0])*(y-c[1]))/den
        wb=((c[1]-a[1])*(x-c[0])+(a[0]-c[0])*(y-c[1]))/den;wc=1-wa-wb
        region=zbuffer[ymin:ymax+1,xmin:xmax+1];inside=(wa>=0)&(wb>=0)&(wc>=0)
        region[inside]=np.maximum(region[inside],(wa*a[2]+wb*b[2]+wc*c[2])[inside])
    return zbuffer

def bake(vertices,faces,photos,out,resolution=1024,single_view=False,alignment=None,dimensions=None,projection_vertices=None,texture_photos=None,material_plan=None,side_photos=None,fit_mesh=None,register=False,field=None,high=None,fixed_uv=None):
    """register: ADR-043 camera registration. Every photo is fitted to the finished mesh from any side; the shape photo
    prefers the front, and a photo that fits two sides alike is decided by the pattern it shares with the shape photo.
    high: the generator's fine surface (vertices, faces) in the frame of projection_vertices, whose lines refine it."""
    assert len(photos)==1 if single_view else len(photos)>=2
    import xatlas,trimesh
    from reconstruction_recipe import atomic_json
    if fixed_uv is None:
        atlas=xatlas.Atlas();atlas.add_mesh(vertices.astype(np.float32),faces.astype(np.uint32))
        pack=xatlas.PackOptions();pack.resolution=resolution;pack.padding=6;atlas.generate(pack_options=pack)
        mapping,triangles,uv=atlas[0]
    else:
        mapping,triangles,uv=np.arange(len(vertices)),faces,np.column_stack((fixed_uv[:,0],1-fixed_uv[:,1]))
    reference_vertices=vertices[mapping]
    v=reference_vertices if projection_vertices is None else np.asarray(projection_vertices)[mapping]
    positions,coverage=raster_positions(v.astype(np.float32),np.asarray(triangles,np.int64),uv,resolution)
    mesh=trimesh.Trimesh(v,triangles,process=False)
    normals,_=raster_positions(np.asarray(mesh.vertex_normals,np.float32),np.asarray(triangles,np.int64),uv,resolution)
    normals/=np.maximum(np.linalg.norm(normals,axis=2,keepdims=True),1e-8)
    # A rejected camera retains the original photo framing and visibility space.
    # UV layout stays tied to the original mesh; accepted cameras project the
    # aligned, dimension-fitted surface through the same vertex mapping.
    reference_positions,_=raster_positions(reference_vertices.astype(np.float32),np.asarray(triangles,np.int64),uv,resolution)
    reference_mesh=trimesh.Trimesh(reference_vertices,triangles,process=False)
    reference_normals,_=raster_positions(np.asarray(reference_mesh.vertex_normals,np.float32),np.asarray(triangles,np.int64),uv,resolution)
    reference_normals/=np.maximum(np.linalg.norm(reference_normals,axis=2,keepdims=True),1e-8)
    valid=coverage.astype(bool);colors=np.zeros((*coverage.shape,3),np.float32);best=np.zeros(coverage.shape,np.float32);owner=np.full(coverage.shape,-1,np.int32)
    primary=np.zeros(coverage.shape,bool)
    graze_facing=np.zeros(coverage.shape,np.float32);graze_lum=np.ones(coverage.shape,np.float32);graze_colour=np.zeros((*coverage.shape,3),np.float32)
    guide=None
    if field is not None and material_plan is not None:
        import surface_colour as SC
        extent=float(np.ptp(v,axis=0).max());generated=SC.sample(field,positions,normals,valid,extent);guide_labels,found=SC.materials(generated,positions,valid,extent)
        guide=dict(labels=guide_labels,materials=found,observed=[None]*len(found),grain=SC.grain(SC.sample(SC.along_grain(field),positions,normals,valid,extent),guide_labels,positions,normals,valid,extent))
    if field is not None and high is not None:
        from scipy.spatial import cKDTree
        points_tree=cKDTree(np.asarray(field['points'],np.float32));colour_near=lambda p:np.asarray(field['values'])[points_tree.query(p,workers=-1)[1]][:,:3]
    camera_reports=[];detail=np.ones((*coverage.shape,3),np.float32);observed_low=np.zeros((*coverage.shape,3),np.float32);registered=np.zeros(coverage.shape,bool)
    direct_projection=np.zeros(coverage.shape,bool)
    approximate_projection=np.zeros(coverage.shape,bool)
    near_occlusion=np.zeros(coverage.shape,bool);seen_facing=np.zeros(coverage.shape,np.float32)
    source_xy=np.full((*coverage.shape,2),np.nan,np.float32);source_view=np.full(coverage.shape,-1,np.int32);views=[]
    pattern_seen=np.zeros(coverage.shape,np.float32);pattern_known=np.zeros(coverage.shape,bool)
    delit=np.zeros(coverage.shape,bool)
    def pattern_agreement(photo,camera):
        from photo_camera import project
        ys,xs=np.where(pattern_known)
        if len(ys)<PATTERN_MIN_TEXELS:return None
        pick=np.random.default_rng(0).permutation(len(ys))[:60000];ys,xs=ys[pick],xs[pick]
        points=positions[ys,xs];uv_image,depth=project(points,camera)
        ray=np.array(camera['target'])+np.array(camera['normal'])*camera['distance']-points;ray/=np.maximum(np.linalg.norm(ray,axis=1,keepdims=True),1e-8)
        screen,vertex_depth=project(v,camera);z=depth_buffer(*screen.T,vertex_depth,triangles,photo.shape[:2],True)
        coords=[uv_image[:,1],uv_image[:,0]];near=map_coordinates(z,coords,order=0,mode='constant',cval=1e6)
        good=(np.sum(normals[ys,xs]*ray,axis=1)>.3)&(1/depth>=near-max(np.ptp(v,axis=0).max()*.01/np.min(vertex_depth)**2,1e-8))&(map_coordinates(photo[:,:,3],coords,order=0,mode='constant',cval=0)>.8)
        if good.sum()<PATTERN_MIN_TEXELS:return None
        a=map_coordinates(photo_pattern(photo),coords,order=1,mode='constant',cval=0)[good];b=pattern_seen[ys,xs][good]
        return float(np.corrcoef(a,b)[0,1]) if a.std()>1e-4 and b.std()>1e-4 else 0.
    def project_photo(i,row,photo,texture_only=False):
        """Project one photo; texture-only side photos are used only through an accepted camera."""
        cam,right=map(np.asarray,CAMERAS[row['view']]);up=np.array([0,0,1])
        from photo_camera import fit,project,to_world
        dims=np.asarray(dimensions if dimensions is not None else np.ptp(v,axis=0))
        photo_dims=dims if row['view'] in ['front','back'] else dims[[1,0,2]]
        # A texture-only side profile tolerates a wider outline difference (ADR-031: the generated depth
        # profile differs locally, e.g. at handles); the full-resolution IoU check below still applies.
        limits={'boundary_limits':(3.,10.)} if texture_only else {}
        # ADR-041: the pose search answers differently after small outline changes. A near-frontal photo fits about as
        # well turned 5 degrees either way (SALA: IoU 0.984-0.988 at -3.85, +5 and -5 degrees), and squaring the shape
        # switched it to the wrong side (doubled drawer lines). Fit on the generated shape before squaring first (the
        # pose it always had); only a photo it cannot fit is fitted on the squared shape (Coccole: IoU 0.74 -> 0.85).
        # Either way the squared surface is projected and checked against the photo outline below.
        if register:
            from mesh_photo_camera import fit_mesh as fit_camera
            if not texture_only:
                pose=fit_camera(photo,v,triangles,azimuth_limit=100,prefer_near=True,boundary_limits=MAIN_BOUNDARY,accept_outer=True)
            else:
                pose=fit_camera(photo,v,triangles,azimuth_limit=180)
                if pose['reason']=='ambiguous-photo-alignment':
                    scores=[pattern_agreement(photo,c) for c in pose['alternatives']];picked=choose_by_pattern(scores)
                    pose['patternAgreement']=[None if x is None else round(float(x),3) for x in scores]
                    if picked is not None:
                        camera=pose['alternatives'][picked];pose.update(accepted=True,reason='ambiguous-outline-decided-by-shared-pattern',camera=camera,azimuthDegrees=pose['alternativeAzimuths'][picked])
                elif pose['accepted'] and abs((pose['azimuthDegrees']+180)%360-180)>90:
                    # A table's back has the outline of its front: a photo fits the rear only when it does not fit the
                    # front as well, or when its pattern is not the front's.
                    twin=fit_camera(photo,v,triangles,azimuth_limit=100)
                    if (twin['accepted'] or twin['reason']=='ambiguous-photo-alignment') and twin['metrics']['iou']>=pose['metrics']['iou']-TWIN_IOU:
                        fronts=[twin['camera']] if twin['accepted'] else twin['alternatives'];turned=[twin['azimuthDegrees']] if twin['accepted'] else twin['alternativeAzimuths']
                        scores=[pattern_agreement(photo,c) for c in fronts]+[None];picked=choose_by_pattern(scores);agreement=[None if x is None else round(float(x),3) for x in scores]
                        if picked is None:pose.update(accepted=False,reason='ambiguous-photo-alignment',patternAgreement=agreement)
                        elif picked<len(fronts):pose=dict(twin,accepted=True,reason='ambiguous-outline-decided-by-shared-pattern',camera=fronts[picked],azimuthDegrees=turned[picked],patternAgreement=agreement)
                pose.pop('alternatives',None)
        else:
         first_v,first_f=(np.asarray(fit_mesh[0]),np.asarray(fit_mesh[1])) if fit_mesh is not None else (v,triangles)
         pose=fit(photo,photo_dims,alignment or {},np.column_stack([first_v@right,first_v@cam,first_v@up]),first_f,**limits)
         if not pose['accepted'] and fit_mesh is not None:
            retry=fit(photo,photo_dims,alignment or {},np.column_stack([v@right,v@cam,v@up]),triangles,**limits)
            if retry['accepted']:pose=dict(retry,fittedOn='squared-shape')
        if pose['accepted']:
            camera=to_world(pose['camera'],cam,right)
            if register and field is not None and high is not None:
                import photo_registration as PR
                draw=lambda c,shape:PR.rendered(v,triangles,c,shape,colour_near,high)
                camera,pose['innerLines']=PR.refine(photo,camera,draw,not texture_only)
                # A front fits its outline about as well from eye height and from above (NORA: 11 and 22 degrees); the
                # photo's inner lines decide between such poses.
                for k,other in enumerate(pose.pop('nearPoses',[])):
                    found,lines=PR.refine(photo,to_world(other,cam,right),draw,not texture_only);lines['nearPose']=k
                    pose.setdefault('nearPoseLines',[]).append({key:lines.get(key) for key in ('after','before','outlineAfter','outlineBefore','applied')})
                    if lines.get('applied') and PR.better_registration(lines,pose['innerLines']):camera,pose['innerLines']=found,lines
            pose['camera']=camera
            screen,depth=project(v,camera);px,py=screen.T
        else:camera=None
        marks={k:row[k] for k in ('textureOnly','mirrored') if k in row}
        camera_reports.append(dict(id=row['id'],view=row['view'],**marks,**pose))
        if texture_only and camera is None:
            from reconstruction_recipe import atomic_json
            atomic_json(out/'camera-fit-diagnostics.json',camera_reports);return False
        xy=np.column_stack((reference_vertices@right,reference_vertices@up));low=xy.min(0);span=np.maximum(np.ptp(xy,axis=0),1e-8)
        # Prepared photos have the same reviewed foreground framing for each input.
        alpha=photo[:,:,3];ys,xs=np.where(alpha>.8);assert len(xs)>100
        x0,x1=xs.min(),xs.max();y0,y1=ys.min(),ys.max()
        if camera is None:
            projected=(xy-low)/span
            px=projected[:,0]*(x1-x0)+x0;py=(1-projected[:,1])*(y1-y0)+y0
            depth=reference_vertices@cam
            camera_reports[-1]['comparisonFallback']=dict(view=row['view'],bounds=[int(x0),int(y0),int(x1),int(y1)])
        # Reciprocal depth interpolates linearly in screen space for pinhole cameras.
        zbuffer=depth_buffer(px,py,depth,triangles,alpha.shape,camera is not None)
        if camera:
            actual_mask=np.isfinite(zbuffer);photograph_mask=alpha>.8
            actual_iou=float(np.sum(actual_mask&photograph_mask)/max(1,np.sum(actual_mask|photograph_mask)))
            pose['meshSilhouetteIoU']=actual_iou
            from mesh_photo_camera import iou_floor
            if actual_iou<=(.7 if pose.get('openingsDiffer') else iou_floor(photograph_mask,.84)):
                pose['rejectedCamera']=pose.pop('camera');pose.update(accepted=False,reason='actual-mesh-silhouette-disagreement');camera=None
                projected=(xy-low)/span;px=projected[:,0]*(x1-x0)+x0;py=(1-projected[:,1])*(y1-y0)+y0;depth=reference_vertices@cam
                pose['comparisonFallback']=dict(view=row['view'],bounds=[int(x0),int(y0),int(x1),int(y1)])
                zbuffer=depth_buffer(px,py,depth,triangles,alpha.shape,False)
            camera_reports[-1]=dict(id=row['id'],view=row['view'],**marks,**pose)
        from reconstruction_recipe import atomic_json
        atomic_json(out/'camera-fit-diagnostics.json',camera_reports)
        if texture_only and camera is None:return False
        if camera:
            uv_image,point_depth=project(positions.reshape(-1,3),camera)
            u=uv_image[:,0].reshape(coverage.shape);w=uv_image[:,1].reshape(coverage.shape);point_depth=point_depth.reshape(coverage.shape)
            ray=np.array(camera['target'])+np.array(camera['normal'])*camera['distance']-positions
            ray/=np.maximum(np.linalg.norm(ray,axis=2,keepdims=True),1e-8)
            facing=np.sum(normals*ray,axis=2)
        else:
            u=((reference_positions@right)-low[0])/span[0]*(x1-x0)+x0
            w=(1-((reference_positions@up)-low[1])/span[1])*(y1-y0)+y0
            facing=reference_normals@cam
        extra=bool(row.get('extraView'))
        if extra:
            # Other-angle photos: their silhouette rim holds floor shadow and background; keep the interior only.
            from scipy.ndimage import binary_erosion
            alpha=alpha*binary_erosion(alpha>.8,iterations=TEXTURE_ONLY_RIM_PX)
            # ADR-040: the edges between faces (a tabletop's rim line) are registered only to the outline's accuracy
            # (several px for these photos) and landed inside the top as a dark arc. Leave edge pixels out; the
            # photographed grain is continued across them. Wood grain is far weaker than these edges.
            from scipy.ndimage import gaussian_gradient_magnitude,binary_dilation
            fg=alpha>.8;edge=gaussian_gradient_magnitude(detail_luminance(photo[:,:,:3]),EXTRA_EDGE_SIGMA)
            if fg.any():alpha=alpha*~binary_dilation(edge>np.median(edge[fg])*EXTRA_EDGE_FACTOR,iterations=EXTRA_EDGE_PX)
        if register and not texture_only and camera is not None:
            from observed_parts import ghost_hardware
            ghost=ghost_hardware(photo,zbuffer)
            if ghost.any():
                camera_reports[-1]['excludedDuplicateHardwarePixels']=int(ghost.sum())
                alpha=alpha.copy();alpha[ghost]=0
                photo=photo.copy();photo[:,:,3]=alpha
        coords=np.array([w,u]);sample_alpha=map_coordinates(alpha,coords,order=0,mode='constant',cval=0)
        # ADR-040: fade each photo out toward its outline. A hard stop where one photo's view ends (shape and
        # registration differ by a few pixels) left a visible step in the grain on a tabletop.
        inside=distance_transform_edt(alpha>.8);reach=max(2.,max(x1-x0,y1-y0)*PHOTO_FEATHER)
        feather=map_coordinates(np.clip(inside/reach,0,1),coords,order=1,mode='constant',cval=0)
        surface_depth=map_coordinates(zbuffer,coords,order=0,mode='constant',cval=-1e6)
        # ADR-040: within a few px of an occlusion edge (a leg in front of a panel) the photo's pixels of the nearer
        # object land on the farther surface within the registration error (Porto: the leg's pale surface on the panel).
        from scipy.ndimage import binary_dilation,maximum_filter,minimum_filter
        finite=np.isfinite(zbuffer);zb=np.where(finite,zbuffer,np.nan)
        hi=maximum_filter(np.where(finite,zbuffer,-np.inf),3);lo=minimum_filter(np.where(finite,zbuffer,np.inf),3)
        jump=finite&np.isfinite(hi)&np.isfinite(lo)&((hi-lo)>OCCLUSION_JUMP*np.nanmax(np.abs(zb)))
        occluding=binary_dilation(jump,iterations=OCCLUSION_EDGE_PX)
        occluded_here=map_coordinates(occluding.astype(np.float32),coords,order=0,mode='constant',cval=0)>.5
        visible=(1/point_depth>=surface_depth-max(np.max(dims)*.01/np.min(depth)**2,1e-8)) if camera else (reference_positions@cam)>=surface_depth-max(np.ptp(depth)*.015,1e-5)
        score=np.maximum(facing,0)**3*sample_alpha*visible*valid*feather
        # ADR-040: an other-angle photo is registered only to its outline (several px). On a face it sees at a slant
        # that error is stretched (Porto: the top's edge landed on the side panel as a diagonal streak).
        if extra:score=score*(facing>=EXTRA_MIN_FACING)
        choose=(score>best)&(sample_alpha>.8)&(score>.02)
        # ADR-039: other-angle photos only fill surfaces no shape-input or studio photo saw; they never replace them.
        if row.get('extraView'):choose&=~primary
        for k in range(3):colors[:,:,k][choose]=map_coordinates(photo[:,:,k],coords,order=1,mode='constant',cval=0)[choose]
        if material_plan is not None:
            # ADR-040: an other-angle photo has its own lighting; its broader light and shade (a shadow cast by a top's
            # overhang) painted a diagonal streak on Porto's panel. From it take only fine detail: grain and joints.
            groups=None
            if register and camera is not None:
                groups=facing_weights(camera,v,triangles,np.asarray(mesh.vertex_normals),photo.shape[:2])
                if guide is None:groups=light_groups(photo,groups,material_plan)
                else:
                    shown=SC.photo_labels(guide['labels'],positions,valid,lambda p:project(p,camera),zbuffer,max(np.max(dims)*.01/np.min(depth)**2,1e-8),photo[:,:,3]>.8,len(guide['materials']))
                    if shown is not None:
                        if not texture_only and not any(c is not None for c in guide['observed']):guide['observed']=SC.observed(photo,shown[1],photo[:,:,3]>.8,len(guide['materials']));guide['shown']=(photo,shown[1])
                        groups=np.concatenate([groups*shown[0][:,:,k:k+1] for k in range(shown[0].shape[2])],axis=2)
            ratio=photo_detail(photo,EXTRA_DETAIL_SCALE if extra else None,groups)
            low=photo_local_colour(photo)
            if register and extra and camera is not None and not row.get('mirrored'):
                normal_primary=np.asarray(views[0][1]['normal']) if views else None
                if normal_primary is not None and normal_primary@np.asarray(camera['normal'])<.94:
                    overlap=primary&direct_projection&(score>.12)&(sample_alpha>.8)&(seen_facing>.5)&~occluded_here&~near_occlusion
                    overlap&=detail_luminance(detail)>1.18
                    iy,ix=np.nonzero(overlap)
                    coords_sparse=coords[:,iy,ix]
                    sample=lambda image:np.column_stack([map_coordinates(image[:,:,k],coords_sparse,order=1) for k in range(3)])
                    alternate=sample(ratio);hits=view_dependent_light(detail[iy,ix],alternate,observed_low[iy,ix],sample(low))
                    iy,ix=iy[hits],ix[hits];detail[iy,ix]=1.;delit[iy,ix]=True
                    colors[iy,ix]=observed_low[iy,ix]
            # Another photo's white balance must not tint this surface: take only its lightness detail.
            if extra:ratio=np.repeat(detail_luminance(ratio)[:,:,None],3,axis=2)
            for k in range(3):detail[:,:,k][choose]=map_coordinates(ratio[:,:,k],coords,order=1,mode='constant',cval=1)[choose]
            for k in range(3):observed_low[:,:,k][choose]=map_coordinates(low[:,:,k],coords,order=1,mode='constant',cval=0)[choose]
            if camera is not None and not extra:
                # Shallow views (a tabletop seen from 10-15 degrees) are below the projection threshold, yet resolve
                # boards, knots and colour along the surface. Keep their lightness detail and colour separately.
                shallow=(facing>=GRAZE_MIN_FACING)&(facing>graze_facing)&(sample_alpha>.8)&visible&valid
                graze_facing[shallow]=facing[shallow]
                graze_lum[shallow]=map_coordinates(detail_luminance(ratio),coords,order=1,mode='constant',cval=1)[shallow]
                for k in range(3):graze_colour[:,:,k][shallow]=map_coordinates(low[:,:,k],coords,order=1,mode='constant',cval=0)[shallow]
        near_occlusion[choose]=occluded_here[choose];seen_facing[choose]=facing[choose]
        if register and not texture_only and camera is not None:
            seen_here=choose&(facing>.3);pattern_seen[seen_here]=map_coordinates(photo_pattern(photo),coords,order=1,mode='constant',cval=0)[seen_here];pattern_known[seen_here]=True
        best[choose]=score[choose];owner[choose]=i;registered[choose]=camera is not None;primary[choose]=not row.get('extraView')
        direct_projection[choose]=camera is not None and not row.get('mirrored')
        approximate_projection[choose]=camera is None and not row.get('mirrored')
        if camera is not None:
            # Where each texel was photographed: lets material synthesis take large exemplars from the photo.
            source_xy[choose]=np.stack([u,w],-1)[choose];source_view[choose]=len(views);views.append((photo,camera))
        else:source_view[choose]=-1
        return True
    for i,row in enumerate(photos):
        photo=texture_photos[row['id']] if texture_photos is not None else np.asarray(Image.open(out/row['processedFile']).convert('RGBA'),np.float32)/255
        project_photo(i,row,photo)
    # Studio side profiles (ADR-027) are texture evidence only, never shape conditioning. Which side a
    # profile shows is decided by the registered silhouette: the photo on one side and its mirror on the
    # other, trying the opposite assignment only when the first is rejected.
    extra_views=[row for row in side_photos or [] if row.get('extraView')]
    if extra_views:
        # ADR-040: a listing mixes finishes (Porto: oak and walnut shot from other angles, both labelled the same
        # product). An other-angle photo whose overall colour is far from the shape-input photos shows another
        # finish or an ambience shot, and its grain and tone do not belong on this surface.
        from multiview_photos import srgb_to_lab
        def overall(image):return srgb_to_lab(np.clip(foreground_material(image)[None],0,1))[0]
        reference=np.median([overall(texture_photos[r['id']] if texture_photos is not None else np.asarray(Image.open(out/r['processedFile']).convert('RGBA'),np.float32)/255) for r in photos],axis=0)
        kept=[]
        for row in extra_views:
            difference=float(np.linalg.norm(overall(texture_photos[row['id']])-reference))
            if difference<=EXTRA_MAX_DELTA_E:kept.append(row)
            else:camera_reports.append(dict(id=row['id'],view=row['assessment']['view'],textureOnly=True,accepted=False,reason='different-overall-colour',overallDeltaE=round(difference,1)))
        extra_views=kept
    from multiview_reconstruction import EXTRA_TEXTURE_PHOTOS
    used_extra=0
    extra_owner_ids = {}
    for row in extra_views:
        if used_extra>=EXTRA_TEXTURE_PHOTOS:break
        # Whole-product photos from other angles (3/4 views are often labelled front): try the labelled side first.
        labelled=row['assessment']['view'];order=['front'] if register else [labelled]+[v for v in ('front','back','left','right') if v!=labelled]
        for view in order:
            index = len(photos) + 1 + used_extra
            if project_photo(index,dict(row,view=view,textureOnly=True),texture_photos[row['id']],True):
                extra_owner_ids[index] = row['id']
                used_extra += 1
                break
    for row in [r for r in side_photos or [] if not r.get('extraView')]:
        image=texture_photos[row['id']];mirror=np.ascontiguousarray(image[:,::-1])
        index = len(photos) + 1 + len(extra_owner_ids)
        for first,second in (('left','right'),('right','left')):
            if project_photo(index,dict(row,view=first,textureOnly=True),image,True):
                extra_owner_ids[index] = row['id']
                project_photo(index,dict(row,view=second,textureOnly=True,mirrored=True),mirror,True)
                break
    photographed=best>0
    projection_evidence = None
    if register:
        ids = {i: row['id'] for i, row in enumerate(photos)}
        ids.update(extra_owner_ids)
        projection_evidence = dict(
            validTexels=int(np.count_nonzero(valid)),
            alignedTexels=int(np.count_nonzero(direct_projection & valid)),
            photos=[dict(id=ident,
                         alignedTexels=int(np.count_nonzero((owner == i) & direct_projection & valid)),
                         approximateTexels=int(np.count_nonzero((owner == i) & approximate_projection & valid)))
                    for i, ident in ids.items()])
    mirrored=dict(leftRight=0,frontBack=0,frontBackMaterialOnly=0,shallowMaterialOnly=0)
    if register and material_plan is not None:
        size=float(np.ptp(v,axis=0).max())
        # A seat or top seen too shallowly for its pattern still shows its colour (KAINO's fabric seat became wood).
        shallow_seen=valid&~(best>0)&(graze_facing>=GRAZE_MIN_FACING)
        if guide is not None:shallow_seen[:]=False
        for a in (colors,observed_low):a[shallow_seen]=graze_colour[shallow_seen]
        best[shallow_seen]=1e-3;mirrored['shallowMaterialOnly']=int(shallow_seen.sum())
        def flat(a):return a.reshape(-1,*a.shape[2:])
        def copy(t,s,fine):
            if guide is not None:same=flat(guide['labels'])[t]==flat(guide['labels'])[s];t,s=t[same],s[same]
            for a in (colors,observed_low):flat(a)[t]=flat(observed_low)[s]
            if fine:
                flat(detail)[t]=flat(detail)[s];flat(best)[t]=flat(best)[s]*.9;flat(registered)[t]=flat(registered)[s]
            else:flat(best)[t]=1e-3
        t,s=mirror_sources(positions,normals,(best>2e-3)&registered,valid&~(best>2e-3),0,size);copy(t,s,True);mirrored['leftRight']=len(t)
        # Front and back differ (doors, handles): their detail is never copied, only which material it is.
        side=np.abs(normals[:,:,1])<.5;known=(best>2e-3)&registered
        t,s=mirror_sources(positions,normals,known&side,valid&~(best>0)&side,1,size);copy(t,s,True);mirrored['frontBack']=len(t)
        # Only for boards (a bed's head and foot): a cabinet's back is not what its doors are made of.
        t,s=mirror_sources(positions,normals,known,valid&~(best>0)&~side&(guide is None),1,size);thin=thin_boards(positions,normals,valid,t,size)
        if len(t):copy(t[thin],s[thin],False)
        mirrored['frontBackMaterialOnly']=int(thin.sum())
    seen=best>0
    if material_plan is not None:
        from material_synthesis import generate_atlas
        parts=None
        if guide is None:
            from surface_parts import face_parts,part_map
            labels,fraction,parts_report=face_parts(v,np.asarray(triangles,np.int64))
            parts=dict(map=part_map(np.asarray(triangles,np.int64),uv,resolution,labels),fraction=fraction,report=parts_report)
        synthesis=generate_atlas(positions,normals,valid,colors,seen,material_plan,out,photos,detail=detail,detail_weight=np.clip(best/.2,0,1)*registered,observed_low=observed_low,exemplar_views=dict(xy=source_xy,view=source_view,views=views),surface_parts=parts,colour_override=primary,near_occlusion=near_occlusion,seen_facing=seen_facing,guide=guide,
            shallow=dict(weight=np.clip((graze_facing-GRAZE_MIN_FACING)/GRAZE_RAMP,0,1)*(graze_facing>0),lightness=graze_lum,colour=graze_colour),
            direct_projection=direct_projection if register else None)
        contributions=[dict(id=p['id'],texels=int(np.sum(owner==i))) for i,p in enumerate(photos)]
        appearance=dict(contributions=contributions,coveredTexels=int(seen.sum()),inferredTexels=int(np.sum(valid&~seen)),
            projection='material-identification-and-photo-colour-detail',photoDetail=DETAIL_MODE,cameras=camera_reports,mirroredTexels=mirrored,photographedTexels=int(photographed.sum()),viewDependentLightTexels=int(delit.sum()),synthesis=synthesis)
        if register:
            appearance['photoProjection'] = projection_evidence
            appearance['extraContributions'] = [
                dict(id=photo_id, texels=int(np.count_nonzero(owner == index)))
                for index, photo_id in extra_owner_ids.items()
            ]
        return v,np.asarray(triangles,np.int64),np.column_stack((uv[:,0],1-uv[:,1])),appearance
    atomic_json(out/'surface-coverage-diagnostics.json',dict(covered=int(seen.sum()),total=int(valid.sum()),fraction=float(seen.sum()/max(1,valid.sum())),perPhoto=[int(np.sum(owner==i)) for i in range(len(photos))]))
    fraction=float(seen.sum()/max(1,valid.sum()))
    material_fallback=None
    if fraction<=.15:
        # Only an explicitly disclosed single-photo material estimate may omit
        # registered texture. Multi-view/accepted-camera failures remain failures.
        assert single_view and not any(c['accepted'] for c in camera_reports),'Insufficient real-photo surface coverage'
        color=foreground_material(photo)
        material_fallback=dict(mode='foreground-color-estimate',reason='insufficient-confirmed-texture-coverage',measuredProjectedFraction=fraction,foregroundRgb=color.tolist())
        colors[:]=color;seen[:]=False;owner[:]=-1
    contributions=[dict(id=p['id'],texels=int(np.sum(owner==i))) for i,p in enumerate(photos)]
    assert material_fallback or sum(c['texels']>max(100,valid.sum()*.001) for c in contributions)>=(1 if single_view else 2),'Input photographs must actually contribute visible texture texels'
    # Unobserved surfaces are estimated. Do not stretch edge highlights/background
    # into strips across an unseen top or side. Use the robust observed body color.
    if material_fallback is None:
        observed=colors[seen];light=observed@np.array([.2126,.7152,.0722])
        mid=observed[(light>=np.quantile(light,.2))&(light<=np.quantile(light,.8))]
        colors[~seen]=np.median(mid,axis=0)
    Image.fromarray(np.uint8(np.clip(colors[::-1],0,1)*255)).save(out/'base-color.png')
    Image.new('RGB',(resolution,resolution),(128,128,255)).save(out/'normal.png')
    Image.new('L',(resolution,resolution),175).save(out/'roughness.png');Image.new('L',(resolution,resolution),0).save(out/'metallic.png')
    appearance=dict(contributions=contributions,coveredTexels=int(seen.sum()),inferredTexels=int(np.sum(valid&~seen)),projection='per-photo-pinhole-with-depth-visibility-and-recorded-fallback',cameras=camera_reports)
    if material_fallback:appearance.update(fallback=material_fallback,projection='foreground-color-estimate',warning=MATERIAL_WARNING)
    return v,np.asarray(triangles,np.int64),np.column_stack((uv[:,0],1-uv[:,1])),appearance
