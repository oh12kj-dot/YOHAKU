"""Single-photo furniture shape: TRELLIS.2 (512) -> surface rebuild at 256 -> 50,000 faces, plus the original
surface for the normal map (ADR-043 section 9). The same settings for every product."""
import time
import numpy as np
import comfy_runtime
GENERATOR='TRELLIS.2';RESOLUTION=512;REMESH=384;MAX_FACES=50000;TARGET_FACES=49000   # closing holes adds a few hundred
SEEDS=dict(structure=56,shape=42,texture=43)
# Connected pieces below these shares of the largest piece's surface AND bounding diagonal are cut-out crumbs.
CRUMB_AREA=.002;CRUMB_SPAN=.06
FELL_IN=.7                    # area of a wider wrap against the first one (one skin: .85-1)

def _log(timings,name,fn):
    began=time.perf_counter();value=fn();timings[name]=round(time.perf_counter()-began,2);return value

def square(rgba,size=1024):
    """RGBA photo -> the square, black-padded crop TRELLIS.2 expects (ComfyUI's ImageCropToMask, padding 1)."""
    import torch
    import comfy_extras.nodes_images as NI
    a=np.asarray(rgba.convert('RGBA'),np.float32)/255
    image=torch.from_numpy(a[None,:,:,:3].copy());alpha=torch.from_numpy(a[None,:,:,3].copy())
    return NI.ImageCropToMask.execute(image,alpha,size,size,1.,0,'#000000').args[0]

FLOOR_FILL=.95;FLOOR_LAYERS=4;FLOOR_OBJECT=.75
def without_floor(voxels):
    """The model sometimes stands a low, flat product on an invented floor that fills its whole working volume, which
    also shrinks the product. Returns the product alone, refilling a 32-cell volume, or None when there is no floor.

    voxels: 64x64x64 occupancy, third axis up. A floor is a thin full-size plate at the very bottom with everything
    above it clearly smaller in both directions; a product's own base never fills the volume to all four borders."""
    d=np.asarray(voxels,bool);n=d.shape[0];layers=d.sum((0,1));used=np.flatnonzero(layers)
    if not len(used):return None
    top=used[0]
    while top<used[-1]+1 and layers[top]>=FLOOR_FILL*n*n:top+=1
    if top==used[0] or top-used[0]>FLOOR_LAYERS:return None
    rest=d[:,:,top:];where=np.argwhere(rest)
    if len(where)<50:return None
    low,high=where.min(0),where.max(0)+1;extent=high-low
    if max(extent[0],extent[1])>FLOOR_OBJECT*n:return None
    size=int(extent.max());cells=32;out=np.zeros((cells,)*3,bool);offset=(size-extent)/2
    index=[[np.unique(np.clip(np.floor((np.array([i,i+.999])*size/cells)-offset[k]),-1,extent[k]).astype(int)) for i in range(cells)] for k in range(3)]
    solid=rest[low[0]:high[0],low[1]:high[1],low[2]:high[2]]
    pick=[[[j for j in cell if 0<=j<extent[k]] for cell in index[k]] for k in range(3)]
    for x,a in enumerate(pick[0]):
        for y,b in enumerate(pick[1]):
            for z,c in enumerate(pick[2]):
                if a and b and c and solid[np.ix_(a,b,c)].any():out[x,y,z]=True
    return out

PROPORTION_STEP=.12;PROPORTION_REACH=.6;CELLS=32   # below about .1 the correction changes more than it repairs (KRUKI)
def voxel_surface(voxels):
    """Outer faces of a voxel grid (third axis up) as triangles in the editor frame (Z up, front toward +Y)."""
    d=np.pad(np.asarray(voxels,bool),1);points=[];quads=[];total=0
    for axis in range(3):
        for side in (0,1):
            hit=np.argwhere(d&~np.roll(d,1-2*side,axis));a,b=[k for k in range(3) if k!=axis]
            corner=np.repeat(hit[:,None].astype(float),4,1);corner[:,:,axis]+=side;corner[:,[1,2],a]+=1;corner[:,[2,3],b]+=1
            points.append(corner.reshape(-1,3));quads.append(total+np.arange(len(hit)*4).reshape(-1,4));total+=len(hit)*4
    p,index=np.unique(np.concatenate(points),axis=0,return_inverse=True);q=index.ravel()[np.concatenate(quads)]
    return p*[1,-1,1],np.concatenate([q[:,[0,1,2]],q[:,[0,2,3]]])

def proportion_gap(span,dims):
    """Log difference from the listed proportions per axis, against the axis in the middle."""
    r=np.log(np.asarray(span,float)/np.asarray(dims,float));return r-np.median(r)

GROW_SPREAD=.02
def with_proportions(fine,gap,step=PROPORTION_STEP):
    """64-cell structure -> 32-cell structure with only the axes that are clearly off (log `gap`) corrected, or None when an
    axis cannot grow in the working volume. The detail of the shape is generated on it afterwards.

    Longer: sections that equal their neighbour are repeated, so boards and legs keep their thickness. Shorter: the axis is
    pooled from the fine cells (from the 32-cell structure legs and gaps one cell wide would merge). Other axes keep every
    cell."""
    d=np.asarray(fine,bool);w=np.argwhere(d);low=w.min(0)//2*2;high=-(-(w.max(0)+1)//2)*2;solid=d[tuple(slice(a,b) for a,b in zip(low,high))]
    count=(np.ptp(w,axis=0)+1)/2
    for k in range(3):
        if gap[k]<=step:
            solid=np.maximum(np.take(solid,range(0,solid.shape[k],2),axis=k),np.take(solid,range(1,solid.shape[k],2),axis=k));continue
        n=max(1,int(np.rint(count[k]*np.exp(-gap[k]))));old=solid.shape[k]
        solid=np.stack([np.take(solid,range(int(i*old/n+1e-6),max(int(i*old/n+1e-6)+1,int(np.ceil((i+1)*old/n-1e-6)))),axis=k).any(axis=k) for i in range(n)],axis=k)
    for k in range(3):
        if gap[k]>=-step:continue
        n=max(solid.shape[k],int(np.rint(count[k]*np.exp(-gap[k]))))
        if n>CELLS:return None
        # How unlike its surroundings each section is. A leg or handle is short, so its neighbours differ.
        section=np.moveaxis(solid,k,0);m=len(section);ids=list(range(m));used=np.zeros(m)
        differ=np.array([np.mean([(section[a]!=section[b]).mean() for b in range(max(0,a-2),min(m,a+3)) if b!=a] or [0]) for a in range(m)])
        while len(ids)<n:
            cost=[(max(differ[a],differ[b])+GROW_SPREAD)*(1+used[a]+used[b]) for a,b in zip(ids[:-1],ids[1:])] if m>1 else [0]
            i=int(np.argmin(cost));used[ids[i]]+=1
            if m>1:used[ids[i+1]]+=1
            ids.insert(i+1,ids[i])
        solid=np.moveaxis(section[ids],0,k)
    ext=np.array(solid.shape)
    if ext.max()>CELLS:return None
    out=np.zeros((CELLS,)*3,bool);at=(CELLS-ext)//2;out[tuple(slice(a,a+b) for a,b in zip(at,ext))]=solid;return out

def listed_structure(fine,photo,dims,residual=None):
    """(corrected 32-cell structure or None, report). Corrects only a clear disagreement with the listed size, along the
    axes the photographed side says are width and depth. `residual`: what an earlier correction of this structure left on
    the finished shape (the cells are coarse: a 45 cm depth of a tall cabinet spans eight)."""
    from mesh_photo_camera import fit_mesh
    extent=np.ptp(np.argwhere(fine),axis=0)+1.
    plain=proportion_gap(extent,dims);sideways=proportion_gap(extent[[1,0,2]],dims)
    if np.abs(plain).max()<=PROPORTION_STEP and np.abs(sideways).max()>np.abs(plain).max():return None,dict(before=np.round(plain,3).tolist())
    v,f=voxel_surface(fine)
    if len(f)>95000:return None,dict(before=np.round(plain,3).tolist(),skipped='structure-too-detailed')
    pose=fit_mesh(photo,upright(v),f,azimuth_limit=180,prefer_near=True,accept_outer=True,boundary_limits=(4,10))
    if not pose['accepted']:return None,dict(before=np.round(plain,3).tolist(),skipped='photo-side-unknown:'+pose['reason'])
    turn=turns(pose.get('azimuthDegrees',0.),extent,dims);target=np.asarray(dims,float)[[1,0,2] if turn%2 else [0,1,2]];gap=proportion_gap(extent,target)
    report=dict(before=np.round(gap,3).tolist(),quarterTurns=turn)
    if np.abs(gap).max()<=PROPORTION_STEP or np.abs(gap).max()>PROPORTION_REACH:return None,report
    if residual is not None:
        report['residual']=np.round(residual,3).tolist();gap=np.where(np.abs(gap)>PROPORTION_STEP,gap+residual,0.)
        return with_proportions(fine,gap,PROPORTION_STEP/3),report
    return with_proportions(fine,gap),report

def trellis(rgba,profile,status=lambda text:None,timings=None,attempt=0,dims=None,photo=None,residual=None):
    """Raw (vertices, faces) tensors and the colour of the surface voxels, in the model frame (Y up). `attempt` changes
    the random seeds; `dims` (listed width, depth, height) with the normalised `photo` corrects the proportions before the
    detail is generated."""
    timings={} if timings is None else timings
    comfy_runtime.start(profile)
    import torch,nodes,comfy.sd,comfy.utils
    import comfy_extras.nodes_trellis2 as T2,comfy_extras.nodes_custom_sampler as CS,comfy_extras.nodes_model_advanced as MA
    from comfy import clip_vision
    with torch.inference_mode():
        def load():
            model=comfy.sd.load_diffusion_model(str(comfy_runtime.verified_path(profile,'shape')))
            vae=comfy.sd.VAE(sd=comfy.utils.load_torch_file(str(comfy_runtime.verified_path(profile,'shapeVae'))));vae.throw_exception_if_invalid()
            colour=comfy.sd.VAE(sd=comfy.utils.load_torch_file(str(comfy_runtime.verified_path(profile,'textureVae'))));colour.throw_exception_if_invalid()
            return model,vae,colour,clip_vision.load(str(comfy_runtime.verified_path(profile,'shapeVision')))
        status('形の生成モデルを読み込んでいます');model,vae,colour_vae,vision=_log(timings,'load',load)
        interval=lambda start:CS.CFGOverride.execute(model,1.,start,1.).args[0]
        structure_model=MA.ModelSamplingSD3().patch(MA.RescaleCFG().patch(interval(.667),.7)[0],5.)[0]
        shape_model=MA.RescaleCFG().patch(interval(.769),.5)[0]
        sample=lambda m,seed,steps,p,q,latent,cfg=7.5:nodes.common_ksampler(m,seed,steps,cfg,'euler','normal',p,q,latent)[0]
        status('写真から立体の形を生成しています')
        p,q=_log(timings,'conditioning',lambda:T2.Trellis2Conditioning.execute(vision,square(rgba)).args)
        s0=_log(timings,'structure',lambda:sample(structure_model,SEEDS['structure']+attempt,12,p,q,T2.EmptyTrellis2LatentStructure.execute(1).args[0]))
        fine=_log(timings,'structureDecode',lambda:T2.VaeDecodeStructureTrellis2.execute(s0,vae,'64').args[0])
        product=without_floor(fine.data[0].bool().cpu().numpy());timings['floorRemoved']=product is not None
        if dims is not None:
            solid=fine.data[0].bool().cpu().numpy() if product is None else np.kron(product,np.ones((2,2,2),bool))
            corrected,timings['proportions']=_log(timings,'proportionSeconds',lambda:listed_structure(solid,photo,dims,residual))
            if corrected is not None:product=corrected;timings['proportions']['corrected']=True
        # The ordinary path is the node's own 32-cell decode: the same 64-cell structure, max-pooled.
        voxels=type(fine)(torch.nn.functional.max_pool3d(fine.data[:,None],2,2,0)[:,0] if product is None else torch.from_numpy(product)[None].to(fine.data))
        p1,q1,latent=T2.Trellis2ShapeStage.execute(p,q,voxels).args
        s1=_log(timings,'shape',lambda:sample(shape_model,SEEDS['shape']+attempt,20,p1,q1,latent))
        mesh,parts=_log(timings,'shapeDecode',lambda:T2.VaeDecodeShapeTrellis.execute(s1,vae).args)
        status('立体全体の素材と色を調べています')
        p2,q2,latent=T2.Trellis2TextureStage.execute(p1,q1,s1).args
        s2=_log(timings,'colour',lambda:sample(model,SEEDS['texture']+attempt,12,p2,q2,latent,1.))
        voxels=_log(timings,'colourDecode',lambda:T2.VaeDecodeTextureTrellis.execute(s2,colour_vae,parts).args[0])
        field=dict(points=((voxels.data[:,-3:].float().cpu()+.5)/RESOLUTION-.5).numpy(),values=voxels.voxel_colors[:,:6].float().cpu().numpy())
        v=mesh.vertices[0].float().cpu();f=mesh.faces[0].long().cpu()
        del mesh,parts,model,vae,colour_vae,vision,structure_model,shape_model,p,q,p1,q1,p2,q2,latent,s0,s1,s2,voxels
    comfy_runtime.release()
    if len(f)<1000 or not bool(torch.isfinite(v).all()):raise ValueError('形の生成結果が空です。')
    return v,f,field

def pieces(v,f):
    """Connected component id per face and, per component, its surface area and bounding diagonal."""
    from scipy.sparse import coo_matrix
    from scipy.sparse.csgraph import connected_components
    n=len(v);e=np.concatenate([f[:,[0,1]],f[:,[1,2]]])
    _,label=connected_components(coo_matrix((np.ones(len(e),np.int8),(e[:,0],e[:,1])),shape=(n,n)),directed=False)
    face=label[f[:,0]];count=label.max()+1
    area=np.bincount(face,np.linalg.norm(np.cross(v[f[:,1]]-v[f[:,0]],v[f[:,2]]-v[f[:,0]]),axis=1)/2,count)
    low=np.full((count,3),np.inf);high=np.full((count,3),-np.inf)
    for j in range(3):np.minimum.at(low[:,j],label,v[:,j]);np.maximum.at(high[:,j],label,v[:,j])
    return face,area,np.linalg.norm(high-low,axis=1)

def open_edges(f):
    """(edges with one face, edges with more than two faces)"""
    e=np.sort(np.concatenate([f[:,[0,1]],f[:,[1,2]],f[:,[2,0]]]),axis=1);_,count=np.unique(e,axis=0,return_counts=True)
    return int(np.sum(count==1)),int(np.sum(count>2))

def fan(v,loop):
    """Triangles closing a boundary loop, shortest diagonal first, wound like the faces around it."""
    loop=list(loop);tri=[]
    while len(loop)>3:
        n=len(loop);d=[np.sum((v[loop[i-1]]-v[loop[(i+1)%n]])**2) for i in range(n)];i=int(np.argmin(d))
        tri.append((loop[(i+1)%n],loop[i],loop[i-1]));loop.pop(i)
    if len(loop)==3:tri.append((loop[2],loop[1],loop[0]))
    return tri

def close_holes(v,f):
    """Fill every boundary loop. The holes of the rebuilt surface are slivers a few triangles wide."""
    e=np.concatenate([f[:,[0,1]],f[:,[1,2]],f[:,[2,0]]]);key=np.sort(e,axis=1)
    _,inverse,count=np.unique(key,axis=0,return_inverse=True,return_counts=True)
    rim=e[count[inverse.ravel()]==1]
    following={}
    for a,b in rim:following.setdefault(int(a),[]).append(int(b))
    added=[]
    while following:
        start=next(iter(following));loop=[start];here=start
        while True:
            options=following.get(here)
            if not options:loop=None;break
            nxt=options.pop()
            if not options:following.pop(here,None)
            if nxt==start:break
            if nxt in loop:          # a pinch: close the inner loop, keep walking the outer one
                cut=loop.index(nxt);added+=fan(v,loop[cut:]);loop=loop[:cut+1]
            else:loop.append(nxt)
            here=nxt
        if loop and len(loop)>=3:added+=fan(v,loop)
    return np.vstack([f,np.asarray(added,f.dtype).reshape(-1,3)]) if added else f

GENTLE=(1.5,2,3,4,5,7)
def fewer_faces(v,f,target):
    """Quadric edge collapse with optimal placement, as gently as the target allows. (ComfyUI's decimation places new
    vertices at edge middles: it left rims and corners nicked, up to 26 degrees off at the worst 3% of the surface
    against 1-3 degrees.)"""
    import fast_simplification
    for gentle in GENTLE:
        rv,rf=fast_simplification.simplify(np.asarray(v,np.float32),np.asarray(f,np.int32),target_count=target,agg=gentle)
        if len(rf)<=target*1.005:break
    rv,rf=np.asarray(rv,np.float64),np.asarray(rf,np.int64);a,b,c=rv[rf[:,0]],rv[rf[:,1]],rv[rf[:,2]]
    good=(np.linalg.norm(np.cross(b-a,c-a),axis=1)>1e-14)&(rf[:,0]!=rf[:,1])&(rf[:,1]!=rf[:,2])&(rf[:,0]!=rf[:,2]);rf=rf[good]
    used=np.unique(rf);index=np.full(len(rv),-1);index[used]=np.arange(len(used));return rv[used],index[rf]

SEE_THROUGH=.003             # share of the surface the generator made see-through (opaque products: none)
WRAP=(384,1.5);WRAP_SMALL=(256,1.);EVEN_OUT=4;WRAP_CLOSER=((384,2.),(384,3.))   # cells along the product, distance of the wrap in cells
ROUNDING=.0008                # share of the size the skin stays outside: a real edge is never a knife edge (about 1 mm)
SMALL_PIECE=.01
def own_pieces(v,f,see_through):
    """(piece per face, kept pieces): closed-in cavities go (their volume is negative), and so do crumbs of the skin."""
    from scipy.sparse import coo_matrix
    from scipy.sparse.csgraph import connected_components
    e=np.concatenate([f[:,[0,1]],f[:,[1,2]]]);_,label=connected_components(coo_matrix((np.ones(len(e),np.int8),(e[:,0],e[:,1])),shape=(len(v),)*2),directed=False)
    face=label[f[:,0]];count=int(label.max())+1;a,b,c=v[f[:,0]],v[f[:,1]],v[f[:,2]];cross=np.cross(b-a,c-a)
    area=np.bincount(face,np.linalg.norm(cross,axis=1)/2,count);volume=np.bincount(face,np.sum(a*cross,axis=1)/6,count)
    main=int(np.argmax(area))
    if volume[np.argmax(np.abs(volume))]<0:volume=-volume
    keep=area>=SMALL_PIECE*area[main]
    if not see_through:keep&=volume>0
    keep[main]=True;return face,keep

def wrapped(v,f,wrap,see_through=False):
    """(vertices, faces) of a smooth skin around the generator's double-layered, cracked surface, put back onto it."""
    import torch,comfy_extras.nodes_mesh_postprocess as MP
    res,band=wrap;low,high=v.min(0).values,v.max(0).values;size=float((high-low).max());scale=(res+3*band)/res*size
    a,b,_=MP.remesh_narrow_band_dc(v,f,resolution=res,scale=scale,center=(low+high)/2,colors=None,band=band,project_back=0.,qef=False,sign_mode='udf',drop_small_components=0.,drop_inverted_components=False,drop_enclosed_components=False)
    # (ComfyUI's own filter of components also cut the tips off table legs.)
    a,b=a.double(),b.long();face,keep=own_pieces(a.cpu().numpy(),b.cpu().numpy(),see_through)
    b=b[torch.as_tensor(keep[face],device=b.device)];used=torch.zeros(len(a),dtype=torch.bool,device=b.device);used[b.reshape(-1)]=True
    index=torch.cumsum(used.long(),0)-1;a,b=a[used],index[b]
    edges=torch.cat([b[:,[0,1]],b[:,[1,2]],b[:,[2,0]]]);degree=torch.zeros(len(a),1,dtype=a.dtype,device=a.device).index_add_(0,edges[:,0],torch.ones(len(edges),1,dtype=a.dtype,device=a.device)).clamp(min=1)
    around=lambda x:torch.zeros_like(x).index_add_(0,edges[:,0],x[edges[:,1]])/degree
    def normals(p):
        n=torch.linalg.cross(p[b[:,1]]-p[b[:,0]],p[b[:,2]]-p[b[:,0]]);out=torch.zeros_like(p)
        for k in range(3):out.index_add_(0,b[:,k],n)
        out=torch.nn.functional.normalize(out,dim=1)
        for _ in range(2):out=torch.nn.functional.normalize(out+around(out),dim=1)
        return out
    n=torch.linalg.cross(a[b[:,1]]-a[b[:,0]],a[b[:,2]]-a[b[:,0]])
    if float((a[b[:,0]]*n).sum())<0:b=b.flip(1);edges=edges.flip(1)
    # Back onto the surface in steps of a cell, then the cell pattern off the edges (shrinking and growing in turn).
    steps=max(1,int(np.ceil(band)));move=(band*scale/res-ROUNDING*size)/steps
    for _ in range(steps):a=a-normals(a)*move
    for _ in range(EVEN_OUT):
        for share in (.5,-.53):a=a+share*(around(a)-a)
    return a,b

PIT_DEPTH=.0012;PIT_SPAN=.07;PIT_NEAR=.06;PIT_CROWD=5;PITTED=60
def pitted(a,b,closed_a,closed_b,size):
    """How many dents of a flat face stand crowded together: relief the generator broke into dashes and dots (fine slats).
    Compared with a wider wrap that closes them."""
    from scipy.spatial import cKDTree
    from scipy.sparse import coo_matrix
    from scipy.sparse.csgraph import connected_components
    def normals(p,t):
        n=np.cross(p[t[:,1]]-p[t[:,0]],p[t[:,2]]-p[t[:,0]]);out=np.zeros_like(p)
        for k in range(3):np.add.at(out,t[:,k],n)
        if np.sum(p[t[:,0]]*n)<0:out=-out
        return out/np.maximum(np.linalg.norm(out,axis=1,keepdims=True),1e-20)
    normal=normals(closed_a,closed_b);distance,near=cKDTree(closed_a).query(a,workers=-1)
    dent=(np.sum((closed_a[near]-a)*normal[near],axis=1)>PIT_DEPTH*size)&(distance<.02*size);ids=np.flatnonzero(dent)
    if not len(ids):return 0
    e=np.concatenate([b[:,[0,1]],b[:,[1,2]],b[:,[2,0]]]);e=e[dent[e[:,0]]&dent[e[:,1]]]
    _,label=connected_components(coo_matrix((np.ones(len(e),np.int8),(e[:,0],e[:,1])),shape=(len(a),)*2),directed=False)
    u,inv,count=np.unique(label[ids],return_inverse=True,return_counts=True);low=np.full((len(u),3),np.inf);high=-low
    for j in range(3):np.minimum.at(low[:,j],inv,a[ids,j]);np.maximum.at(high[:,j],inv,a[ids,j])
    mean=np.stack([np.bincount(inv,normal[near[ids],j]) for j in range(3)],1);mean/=np.maximum(np.linalg.norm(mean,axis=1,keepdims=True),1e-12)
    flat=np.bincount(inv,np.sum(normal[near[ids]]*mean[inv],axis=1)>np.cos(np.radians(18)))/count
    short=(np.linalg.norm(high-low,axis=1)<PIT_SPAN*size)&(flat>.85)&(count>=3)
    if short.sum()<PIT_CROWD:return 0
    centre=np.stack([np.bincount(inv,a[ids,j])/count for j in range(3)],1)
    crowd=cKDTree(centre[short]).query_ball_point(a[ids],PIT_NEAR*size,return_length=True,workers=-1)
    return int(((np.bincount(inv,crowd>=PIT_CROWD)/count>.5)&(flat>.6)).sum())

def rebuild(v,f,timings=None,see_through=False,soft=False):
    """Light surface from TRELLIS.2's double-layered one, and the fine surface it was made from. Returns (vertices, faces,
    fine vertices, fine faces, report) as NumPy arrays. `see_through`: what lies closed in behind glass is kept."""
    timings={} if timings is None else timings
    import torch
    with torch.inference_mode():
        gv,gf=v.cuda().float(),f.cuda().long();span=gv.max(0).values-gv.min(0).values;size=float(span.max());box=2*float(span[0]*span[1]+span[1]*span[2]+span[2]*span[0])
        area=lambda p,t:float(torch.linalg.cross(p[t[:,1]]-p[t[:,0]],p[t[:,2]]-p[t[:,0]]).norm(dim=1).sum()/2)
        def make(wrap):
            try:return wrapped(gv,gf,wrap,see_through),wrap
            except torch.OutOfMemoryError:
                torch.cuda.empty_cache();return wrapped(gv,gf,WRAP_SMALL,see_through),WRAP_SMALL
        (a,b),chosen=_log(timings,'remesh',lambda:make(WRAP));first=area(a,b);pits=0
        ratio=1.
        if not see_through and chosen==WRAP:
            (c,d),_=_log(timings,'remeshCloser',lambda:make((256,2.4)));cpu=lambda x:x.cpu().numpy();ratio=area(c,d)/first
            if not soft:pits=_log(timings,'pits',lambda:pitted(cpu(a),cpu(b),cpu(c),cpu(d),size))
            del c,d
            # Cracks wider than the wrap let it into the hollow body (its inside is as large again), or relief is broken.
            if ratio<FELL_IN or pits>=PITTED:
                for wrap in WRAP_CLOSER[-1:] if pits>=PITTED else WRAP_CLOSER:
                    (c,d),wider=_log(timings,'remeshWide',lambda:make(wrap));sealed=area(c,d)<first*(FELL_IN+.1)
                    if pits>=PITTED or sealed:a,b,chosen=c,d,wider
                    del c,d
                    if sealed:break
                if chosen!=WRAP:
                    # The far way back folds thin rims a little: one ordinary skin around the closed surface.
                    (a,b),_=_log(timings,'remeshAgain',lambda:(wrapped(a.float(),b,WRAP,False),WRAP))
        del gv,gf;a,b=a.float().cpu().numpy(),b.cpu().numpy()
    comfy_runtime.release()
    rv,rf,light=lighter(a,b,timings)
    report=dict(wrap=list(chosen),pits=pits,areaToBox=round(first/box,2),closerArea=round(ratio,2),**light)
    return rv,rf,a.astype(np.float64),b,report

def lighter(a,b,timings=None):
    """(vertices, faces, report) of the light surface the app shows, made from a fine skin."""
    rv,rf=_log({} if timings is None else timings,'decimate',lambda:fewer_faces(a,b,TARGET_FACES))
    face,area,span=pieces(rv,rf);main=int(np.argmax(area))
    drop=(area<area[main]*CRUMB_AREA)&(span<span[main]*CRUMB_SPAN)
    kept=rf[~drop[face]];used=np.unique(kept);index=np.full(len(rv),-1);index[used]=np.arange(len(used));rv,rf=rv[used],index[kept]
    before=open_edges(rf);rf=close_holes(rv,rf);after=open_edges(rf)
    return rv,rf,dict(faces=len(rf),vertices=len(rv),droppedPieces=int(drop.sum()),pieces=int((~drop).sum()),openEdgesBefore=before[0],openEdges=after[0],nonManifoldEdges=after[1])

def without_invented(low_v,low_f,high_v,high_f,field,camera,photo,mm,raw,see_through,timings):
    """Deep narrow openings the photo does not show, covered (`invented_openings`): (low vertices, faces, high vertices,
    faces, field, report). `camera` sees the shape in the photo; `mm` is the shape's millimetres per unit; `raw` is the
    generator's own surface with the wrap that was chosen for it and the quarter turns since: (vertices, faces, wrap, turn).
    The cover is wrapped together with that surface in the same way, so nothing else changes."""
    import torch,invented_openings as IO,photo_registration as PR
    from photo_camera import project
    from scipy.spatial import cKDTree
    values=np.asarray(field['values']);tree=cKDTree(np.asarray(field['points'],np.float64));colour=lambda p:values[tree.query(p,workers=-1)[1]][:,:3]
    draw=lambda c,shape:PR.rendered(low_v,low_f,c,shape,colour,(high_v,high_f))
    camera,lines=_log(timings,'openingsRegistration',lambda:PR.refine(photo,camera,draw))
    _,points=draw(camera,photo.shape[:2]);scaled=dict(camera,target=list(np.asarray(camera['target'],float)*mm),distance=float(camera['distance'])*mm)
    cover,opened,report=IO.invented(points*mm,scaled,photo);report['registration']=dict(applied=bool(lines.get('applied')),after=lines.get('after',lines.get('before')))
    if not cover.any():return low_v,low_f,high_v,high_f,field,dict(report,applied=False)
    seen=IO.depth_view(points*mm,scaled);sheet_v,sheet_f=IO.cover_sheet(cover,opened,seen,scaled);sheet_v=sheet_v/mm
    # What lay inside the covered pits (between the cover and the pit's floor, not the far side of the product) is no
    # longer seen: its colour goes, and the cover takes the colour around it.
    xy,depth=project(field['points'],camera);px=np.clip(np.rint(xy[:,0]).astype(int),0,cover.shape[1]-1);py=np.clip(np.rint(xy[:,1]).astype(int),0,cover.shape[0]-1)
    inside=IO.inside_pits(xy,depth*mm,cover,opened,seen);kept=~inside;near=cKDTree(np.asarray(field['points'],np.float64)[kept]).query(sheet_v,workers=-1)[1]
    original=field;field=dict(field,points=np.vstack([np.asarray(field['points'])[kept],sheet_v]).astype(np.float32),values=np.vstack([values[kept],values[kept][near]]))
    raw_v,raw_f,wrap,turn=raw;wrap=tuple(wrap);own=rotate(sheet_v,(4-turn)%4)[:,[0,2,1]]
    with torch.inference_mode():
        v=torch.cat([raw_v.float(),torch.as_tensor(own,dtype=torch.float32)]).cuda();f=torch.cat([raw_f.long(),torch.as_tensor(np.asarray(sheet_f)+len(raw_v),dtype=torch.long)]).cuda()
        def skin():
            a,b=wrapped(v,f,wrap,see_through)
            # As in rebuild: a wider wrap is followed by one ordinary skin around the closed surface.
            return wrapped(a.float(),b,WRAP,False) if wrap in WRAP_CLOSER else (a,b)
        try:a,b=_log(timings,'openingsWrap',skin);a,b=a.double().cpu().numpy(),b.cpu().numpy()
        except torch.OutOfMemoryError:
            del v,f;comfy_runtime.release();return low_v,low_f,high_v,high_f,original,dict(report,applied=False,reason='out-of-memory')
        del v,f
    comfy_runtime.release()
    rv,rf,light=lighter(a,b,timings);turned=lambda x,y:(lambda p,q:(rotate(p,turn),q))(*to_editor(x,y))
    rv,rf=turned(rv,rf);a,b=turned(a,b)
    return rv,rf,a,b,field,dict(report,applied=True,droppedFieldPoints=int(inside.sum()),**light)

def to_editor(v,f):
    """TRELLIS.2 frame (Y up, front toward +Z) -> editor frame (Z up, front toward +Y, positive volume)."""
    v=np.asarray(v,np.float64)[:,[0,2,1]];f=np.asarray(f)
    a,b,c=v[f[:,0]],v[f[:,1]],v[f[:,2]]
    if np.einsum('ij,ij->',a,np.cross(b,c))<0:f=f[:,::-1]
    return v,np.ascontiguousarray(f)

# --- one product -------------------------------------------------------------------------------------------------
ATTEMPTS=3                    # others are tried only when the shape does not match its own photo
SEED_OF=(0,0,1);CORRECTED=(True,False,True)   # the second try drops the size correction, the third changes the seeds
GOOD_IOU=.9
PROPORTION_LIMIT=.15          # |log| difference from the listed proportions that is reported
PROPORTION_MISS=.02          # a shape that must be stretched to its listed size, against one that fits it
PROPORTION_COST=.2            # outline overlap one unit of it is worth between candidates

def upright(v):
    """Centred on the floor, uniform scale kept."""
    low,high=v.min(0),v.max(0);return v-[(low[0]+high[0])/2,(low[1]+high[1])/2,low[2]]

def turns(azimuth,span,dims):
    """Quarter turns about the vertical axis that put the photographed side to the front (0-3).

    The generator's own front is kept for a photo from a corner of it. A photo from its far side turns it around, a
    photo straight at one face makes that face the front, and a listed width/depth that only fits sideways turns it."""
    azimuth=(azimuth+180)%360-180;straight=abs((azimuth+45)%90-45)<=15
    turn=int(round(azimuth/90))%4 if straight else (2 if abs(azimuth)>90 else 0)
    if dims is not None:
        ratio=lambda k:abs(np.log((span[0]/span[1] if k%2==0 else span[1]/span[0])/(dims[0]/dims[1])))
        if ratio(turn)-ratio(turn+1)>.25:
            left,right=(turn+1)%4,(turn+3)%4;away=lambda k:abs((azimuth-90*k+180)%360-180)
            turn=left if away(left)<=away(right) else right
    return turn

def rotate(v,turn):
    """Rotates so that a camera at azimuth 90*turn (from +Y toward +X) ends up in front (+Y)."""
    c,s=[(1,0),(0,1),(-1,0),(0,-1)][turn%4];v=np.asarray(v)
    return np.column_stack([v[:,0]*c-v[:,1]*s,v[:,0]*s+v[:,1]*c,v[:,2]])

def turned_camera(camera,fitted_on,turn):
    """A camera fitted to upright(fitted_on), in the frame of rotate(fitted_on, turn)."""
    low,high=fitted_on.min(0),fitted_on.max(0);offset=np.array([(low[0]+high[0])/2,(low[1]+high[1])/2,low[2]])
    one=lambda x:rotate(np.asarray(x,float)[None],turn)[0].tolist()
    return dict(camera,target=one(np.asarray(camera['target'],float)+offset),normal=one(camera['normal']),right=one(camera['right']),up=one(camera['up']))

BACK_GRID=256;BACK_RELIEF=.0025;BACK_JUMP=.06;BACK_RIM=5;BACK_NEAR=4
BACK_SHARE=.1;BACK_REPEATS=.6;BACK_INNER=.05;BACK_IOU=.03
def back_relief(v,f):
    """How much of the rear surface carries relief, and how much of that repeats relief of the front at the same place
    (a back generated as a second front, with its drawers and knobs). Editor frame, front toward +Y."""
    from scipy.ndimage import binary_dilation,binary_erosion,gaussian_filter
    v=np.asarray(v,np.float64);rng=np.random.default_rng(0);a,b,c=v[f[:,0]],v[f[:,1]],v[f[:,2]];area=np.linalg.norm(np.cross(b-a,c-a),axis=1);i=rng.choice(len(f),2000000,p=area/area.sum())
    r=rng.random((len(i),2));q=np.sqrt(r[:,:1]);p=a[i]*(1-q)+b[i]*(q*(1-r[:,1:]))+c[i]*(q*r[:,1:])
    low=v.min(0);size=float(max(np.ptp(v[:,0]),np.ptp(v[:,2])));pitch=size/BACK_GRID;nx,nz=[int(np.ceil(np.ptp(v[:,k])/pitch))+1 for k in (0,2)]
    i=((p[:,0]-low[0])/pitch).astype(int).clip(0,nx-1)*nz+((p[:,2]-low[2])/pitch).astype(int).clip(0,nz-1)
    back=np.full(nx*nz,np.inf);front=-back;np.minimum.at(back,i,p[:,1]);np.maximum.at(front,i,p[:,1])
    def relief(level):
        known=np.isfinite(level);level=np.where(known,level/size,0.);jump=np.zeros(known.shape,bool)
        for axis in (0,1):
            d=np.abs(np.diff(level,axis=axis))>BACK_JUMP;one,two=[slice(None)]*2,[slice(None)]*2;one[axis]=slice(None,-1);two[axis]=slice(1,None);jump[tuple(one)]|=d;jump[tuple(two)]|=d
        inner=binary_erosion(known,iterations=BACK_RIM)&~binary_dilation(jump|~known,iterations=BACK_RIM)
        weight=(known&~jump).astype(float);smooth=gaussian_filter(level*weight,4)/np.maximum(gaussian_filter(weight,4),1e-6)
        return (np.abs(level-smooth)>BACK_RELIEF)&inner,inner
    rb,ib=relief(back.reshape(nx,nz));rf,fi=relief(front.reshape(nx,nz));both=ib&fi;marked=rb&both
    share=float(marked.sum()/max(1,both.sum()));repeats=float((marked&binary_dilation(rf,iterations=BACK_NEAR)).sum()/max(1,marked.sum()))
    return dict(share=round(share,4),repeats=round(repeats,3),inner=round(float(ib.mean()),4),copied=bool(share>=BACK_SHARE and repeats>=BACK_REPEATS and ib.mean()>=BACK_INNER))

PANEL_SHARE=.5;PANEL_IN=.05;PANEL_OUT=.06;PANEL_RIM=3;PANEL_GAP=8;PANEL_FILL=.4;PANEL_TONE=.1;PANEL_SKIN=.006
def plain_back(low_v,low_f,high_v,high_f,field):
    """A back that repeats the front's drawers and knobs, made plain where the rear is one panel: (low vertices and
    faces, high vertices and faces, field, report). Nothing changes when the rear is not mostly one flat panel (open shelves, tables)."""
    from scipy.ndimage import binary_closing,binary_erosion,binary_fill_holes,median_filter
    v=np.asarray(low_v,np.float64);lo=v.min(0);size=float(max(np.ptp(v[:,0]),np.ptp(v[:,2])));pitch=size/BACK_GRID;nx,nz=[int(np.ceil(np.ptp(v[:,k])/pitch))+1 for k in (0,2)]
    cell=lambda p:(((p[:,0]-lo[0])/pitch).astype(int).clip(0,nx-1),((p[:,2]-lo[2])/pitch).astype(int).clip(0,nz-1))
    rng=np.random.default_rng(0);a,b,c=v[low_f[:,0]],v[low_f[:,1]],v[low_f[:,2]];area=np.linalg.norm(np.cross(b-a,c-a),axis=1);i=rng.choice(len(low_f),2000000,p=area/area.sum());r=rng.random((len(i),2));q=np.sqrt(r[:,:1])
    p=a[i]*(1-q)+b[i]*(q*(1-r[:,1:]))+c[i]*(q*r[:,1:]);level=np.full((nx,nz),np.inf);np.minimum.at(level,cell(p),p[:,1]);known=np.isfinite(level)
    count,edge=np.histogram(level[known],np.arange(level[known].min(),level[known].max()+.008*size,.004*size));k=int(np.argmax(count));near=known&(np.abs(level-edge[k]-.002*size)<=.004*size);plane=float(np.median(level[near]))
    relief=known&(level>=plane-PANEL_OUT*size)&(level<=plane+PANEL_IN*size)
    panel=near|(binary_closing(np.pad(near,PANEL_GAP),iterations=PANEL_GAP)[PANEL_GAP:-PANEL_GAP,PANEL_GAP:-PANEL_GAP]&relief)
    # Relief inside the panel: recessed grooves and knobs standing out of it, nothing deeper.
    panel|=binary_fill_holes(panel)&relief;inner=binary_erosion(panel,iterations=PANEL_RIM);share=float(panel.sum()/known.sum())
    if share<PANEL_SHARE or inner.sum()<PANEL_FILL*inner.size:return low_v,low_f,high_v,high_f,field,dict(applied=False,share=round(share,3))
    # Only what is seen from behind moves; the inside of a thin sheet stays where it is.
    def rear(x):ix=cell(x);return inner[ix]&(x[:,1]>=plane-PANEL_OUT*size)&(x[:,1]<=plane+PANEL_IN*size)&((x[:,1]<=level[ix]+PANEL_SKIN*size)|(x[:,1]<plane))
    def flat(x):
        x=np.array(x,dtype=float,copy=True);on=rear(x);x[on,1]=plane;return x,int(on.sum())
    low2,moved=flat(low_v);report=dict(applied=True,share=round(share,3),movedVertices=moved)
    if field is None:return low2,low_f,high_v,high_f,None,report
    # Grooves between the repeated fronts are slits into the body: one thin sheet covers the panel.
    cover=plane-PANEL_SKIN*size/4;spans=[];growing={}
    for x in range(nx+1):
        line=np.concatenate([[0],inner[x].astype(np.int8),[0]]) if x<nx else np.zeros(nz+2,np.int8);step=np.diff(line);here=set(zip(np.flatnonzero(step==1).tolist(),np.flatnonzero(step==-1).tolist()))
        for run in [r for r in growing if r not in here]:spans.append((growing.pop(run),x,*run))
        for run in here:growing.setdefault(run,x)
    box=lambda x0,x1,z0,z1:[[lo[0]+x*pitch,cover,lo[2]+z*pitch] for x,z in ((x0,z0),(x1,z0),(x1,z1),(x0,z1))]
    first=len(low2)+np.arange(len(spans))*4;low2=np.vstack([low2,np.array([box(*r) for r in spans]).reshape(-1,3)])
    low_f=np.vstack([low_f,np.stack([first,first+1,first+2],1),np.stack([first,first+2,first+3],1)]);report['sheetParts']=len(spans)
    # The fine surface, which the normal map is read from, gets one plain sheet there instead of its grooves.
    high_v=np.asarray(high_v,np.float64);deep=(high_v[:,1]>=plane-PANEL_OUT*size)&(high_v[:,1]<=plane+PANEL_IN*size)&inner[cell(high_v)]
    keep=np.asarray(high_f)[~deep[high_f].all(1)];gx,gz=np.nonzero(inner);corner=np.stack([np.stack([lo[0]+(gx+i)*pitch,np.full(len(gx),cover),lo[2]+(gz+j)*pitch],1) for i,j in ((0,0),(1,0),(1,1),(0,1))],1)
    first=len(high_v)+np.arange(len(gx))*4;high2=np.vstack([high_v,corner.reshape(-1,3)]);faces2=np.vstack([keep,np.stack([first,first+1,first+2],1),np.stack([first,first+2,first+3],1)])
    # The drawer lines drawn in colour on it: each place takes the usual colour of its surroundings when it is off it.
    points=np.array(field['points'],copy=True);values=np.array(field['values'],copy=True);ix=cell(points);on=inner[ix]&(points[:,1]>=plane-PANEL_OUT*size)&(points[:,1]<=plane+PANEL_IN*size);seen=rear(points);repainted=0
    if seen.sum()>1000:
        ix=cell(points[seen]);to=cell(points[on]);total=np.zeros((nx,nz));np.add.at(total,ix,1);known2=total>0
        from scipy.ndimage import distance_transform_edt
        near2=distance_transform_edt(~known2,return_distances=False,return_indices=True);usual=[]
        for k in range(3):
            g=np.zeros((nx,nz));np.add.at(g,ix,values[seen,k]);g=np.where(known2,g/np.maximum(total,1),0)[near2[0],near2[1]];usual.append(median_filter(g,25)[to])
        usual=np.stack(usual,1);w=np.array([.2126,.7152,.0722]);off=np.abs(values[on,:3]@w-usual@w)>PANEL_TONE*(usual@w);c=values[on];c[off,:3]=usual[off];values[on]=c;repainted=int(off.sum());points[on,1]=cover
    return low2,low_f,high2,faces2,dict(field,points=points.astype(np.float32),values=values),dict(report,repainted=repainted)

STAND_BAND=.02;STAND_MARGIN=.05
def stands(v,f):
    """Whether the shape's centre of mass lies over what touches the floor, as a share of its smaller side (a table whose
    rear legs end in the air does not stand). Furniture that really hangs on a wall never decides between candidates."""
    from scipy.spatial import ConvexHull,QhullError
    v=np.asarray(v,np.float64);low,span=v.min(0),np.ptp(v,axis=0);a,b,c=v[f[:,0]],v[f[:,1]],v[f[:,2]];area=np.linalg.norm(np.cross(b-a,c-a),axis=1)
    centre=((a+b+c)/3*area[:,None]).sum(0)/area.sum();touching=v[v[:,2]<low[2]+STAND_BAND*span[2]][:,:2]
    try:hull=ConvexHull(touching)
    except (QhullError,ValueError):return False,-1.
    margin=float(-(hull.equations[:,:2]@centre[:2]+hull.equations[:,2]).max()/max(min(span[:2]),1e-9));return margin>=STAND_MARGIN,round(margin,3)

def is_soft(out):
    """Upholstery has seams and folds on every side; only hard furniture is checked for a copied front."""
    import json
    from pathlib import Path
    plan=Path(out)/'material-plan.json'
    return plan.exists() and any(s['kind'] in ('fabric','leather') for s in json.loads(plan.read_text(encoding='utf-8'))['samples'])

def stop_candidate(good, repeated, gap, whole_size, retry_residual, views):
    return good and not repeated and not retry_residual and (not whole_size or gap<=PROPORTION_LIMIT) and not any(
        row['state']=='disagreement' for row in views)

def alternate_view_checks(vertices,faces,views):
    from mesh_photo_camera import fit_mesh
    result=[]
    for ident,hint,photo in views:
        pose=fit_mesh(photo,upright(vertices),faces,azimuth_limit=180,max_renders=3400,max_seconds=8,search_basins=5)
        az=abs((pose.get('azimuthDegrees',0.)+180)%360-180)
        distinct=(55<=az<=125 if hint=='side' else az>=135 if hint=='back' else az>=55)
        if pose['accepted'] and distinct:state='matched'
        elif hint and not pose.get('searchExhausted') and pose['reason'] in ('actual-mesh-silhouette-disagreement','full-mesh-silhouette-disagreement'):state='disagreement'
        else:state='unconfirmed'
        result.append(dict(id=ident,view=hint or 'unknown',state=state,reason=pose['reason'],
                           iou=round(float(pose.get('fullMeshSilhouetteIoU',pose.get('metrics',{}).get('iou',0))),4)))
    return result

def generate(rgba,profile,dims,out,status=lambda text:None,whole_size=True,alternate_views=(),seed=42):
    """(vertices, faces, high vertices, high faces, colour field, report) in the editor frame, front toward +Y, one common
    scale. `whole_size`: the listed size measures the whole product (not only its base)."""
    from mesh_photo_camera import fit_mesh
    from photo_preparation import normalized_foreground
    photo,_=normalized_foreground(rgba,1024);tries=[];best=None;soft=is_soft(out);residual=None
    seed_offset=(seed-42)%2**31
    for attempt in range(ATTEMPTS):
        timings={};raw_v,raw_f,field=trellis(rgba,profile,status,timings,seed_offset+SEED_OF[attempt],dims if whole_size and (CORRECTED[attempt] or residual is not None) else None,photo,residual if SEED_OF[attempt]==0 else None)
        status('形の表面を整えています');rv,rf,fine_v,fine_f,mesh_report=rebuild(raw_v,raw_f,timings,float((field['values'][:,5]<.65).mean())>=SEE_THROUGH,soft);low_v,low_f=to_editor(rv,rf)
        pose=_log(timings,'camera',lambda:fit_mesh(photo,upright(low_v),low_f,azimuth_limit=180,prefer_near=True,accept_outer=True))
        iou=float(pose.get('fullMeshSilhouetteIoU') or pose.get('metrics',{}).get('iou') or 0)
        tries.append(dict(attempt=attempt,accepted=bool(pose['accepted']),reason=pose['reason'],iou=round(iou,4),azimuthDegrees=pose.get('azimuthDegrees'),timings=timings,mesh=mesh_report))
        standing,margin=stands(upright(low_v),low_f);tries[-1]['standMargin']=margin
        span=np.ptp(low_v,axis=0);turned=np.ptp(rotate(low_v,turns(pose.get('azimuthDegrees',0.),span,dims)),axis=0);off=float(np.abs(proportion_gap(turned,dims)).max()) if whole_size else 0.
        tries[-1]['proportionGap']=round(off,3);score=iou-PROPORTION_COST*max(0.,off-PROPORTION_LIMIT)-(PROPORTION_MISS if off>PROPORTION_LIMIT else 0.)
        fits=bool(pose['accepted']) and not pose.get('openingsDiffer') and standing
        views=[]
        if fits and alternate_views:
            status('別角度の写真で奥行と形を照合しています')
            views=_log(timings,'alternateViews',lambda:alternate_view_checks(rotate(low_v,turns(pose.get('azimuthDegrees',0.),span,dims)),low_f,alternate_views))
        tries[-1]['alternateViews']=views
        rank=(fits,bool(pose['accepted']) and not pose.get('openingsDiffer'),standing,bool(pose['accepted']),
              not whole_size or off<=PROPORTION_LIMIT,-sum(r['state']=='disagreement' for r in views),sum(r['state']=='matched' for r in views),score)
        back=dict(copied=False) if soft else _log(timings,'back',lambda:back_relief(rotate(low_v,turns(pose.get('azimuthDegrees',0.),np.ptp(low_v,axis=0),dims)),low_f));tries[-1]['back']=back
        if back['copied']:
            # A rear that is one panel is simply made plain afterwards; only others (tables, open shelves) are worth another try.
            seen=rotate(low_v,turns(pose.get('azimuthDegrees',0.),np.ptp(low_v,axis=0),dims));back['plain']=plain_back(seen,low_f,seen[:1],low_f,None)[5]['applied']
        repeated=back['copied'] and not back.get('plain')
        good=fits and iou>=min(GOOD_IOU,pose.get('iouFloor',1)+.04)
        # Between shapes that both match the photo, the one whose back repeats the front least.
        both=best is not None and fits and best[0][:-1]==rank[:-1];close=both and abs(score-best[0][-1])<BACK_IOU
        better=best is None or (back.get('share',0)<best_back.get('share',0) if close and best_repeated else rank>best[0])
        if better:best_back=back;best_repeated=repeated;best_good=good;best=(rank,fine_v,fine_f,field,low_v,low_f,pose,attempt,(raw_v,raw_f,mesh_report['wrap']))
        corrected=bool((timings.get('proportions') or {}).get('corrected'));again=corrected and off>PROPORTION_LIMIT and residual is None
        residual=None
        if again:
            quarter=turns(pose.get('azimuthDegrees',0.),span,dims);residual=proportion_gap(span,np.asarray(dims,float)[[1,0,2] if quarter%2 else [0,1,2]])
        best_attempt=tries[best[7]]
        if stop_candidate(best_good,best_repeated,best_attempt['proportionGap'],whole_size,again,best_attempt['alternateViews']):break
        if attempt+1<ATTEMPTS:status('縦横の比が掲載寸法と合わないため、作り直しています' if whole_size and off>PROPORTION_LIMIT else '背面が正面と同じ形になったため、別の候補を生成しています' if best_repeated else '脚や底が床に届いていない形になったため、別の候補を生成しています' if not standing else '形が写真と合わないため、別の候補を生成しています')
    _,fine_v,fine_f,field,low_v,low_f,pose,attempt,raw=best
    high_v,high_f=to_editor(fine_v,fine_f)
    span=np.ptp(low_v,axis=0);turn=turns(pose.get('azimuthDegrees',0.),span,dims);fitted_on=low_v;low_v,high_v=rotate(low_v,turn),rotate(high_v,turn);field=dict(field,points=rotate(field['points'][:,[0,2,1]],turn).astype(np.float32));span=np.ptp(low_v,axis=0)
    openings=dict(applied=False,reason='no-camera')
    slots=dict(applied=False,slots=0)
    if pose['accepted'] and pose.get('camera') is not None:
        status('写真に写っていない穴がないか調べています')
        mm=float(np.exp(np.median(np.log(np.asarray(dims,float)/np.maximum(span,1e-12)))));timings=tries[attempt]['timings']
        low_v,low_f,high_v,high_f,field,openings=without_invented(low_v,low_f,high_v,high_f,field,turned_camera(pose['camera'],fitted_on,turn),photo,mm,(*raw,turn),float((field['values'][:,5]<.65).mean())>=SEE_THROUGH,timings)
        if not soft and pose.get('openingsDiffer'):
            from observed_parts import remove_slabs
            camera=turned_camera(pose['camera'],fitted_on,turn)
            low,high,slots=_log(timings,'observedSlots',lambda:remove_slabs((low_v,low_f),(high_v,high_f),camera,photo,MAX_FACES))
            low_v,low_f=low;high_v,high_f=high
            if slots['applied']:
                from mesh_photo_camera import silhouette
                from photo_camera import project
                from scipy.ndimage import binary_fill_holes
                xy,_=project(low_v,camera);mask=photo[:,:,3]>.5;gaps=binary_fill_holes(mask)&~mask
                pose['openingsDiffer']=bool(silhouette(xy,low_f.astype(np.int64),len(photo))[gaps].mean()>.4)
    ratio=np.log(span/np.asarray(dims,float));ratio-=np.median(ratio)
    panel=dict(applied=False)
    if best_back['copied']:low_v,low_f,high_v,high_f,field,panel=plain_back(low_v,low_f,high_v,high_f,field)
    report=dict(generator=GENERATOR,plainBack=panel,inventedOpenings=openings,observedSlots=slots,resolution=RESOLUTION,remesh=REMESH,targetFaces=MAX_FACES,chosenAttempt=attempt,backMayRepeatFront=bool(best_back['copied']) and not panel['applied'],attempts=tries,quarterTurns=turn,
        alternateViews=tries[attempt]['alternateViews'],matchesPhoto=bool(pose['accepted']),openingsDiffer=bool(pose.get('openingsDiffer')),stands=tries[attempt]['standMargin']>=STAND_MARGIN,photoIoU=tries[attempt]['iou'],photoReason=pose['reason'],
        proportionLogDifference=np.round(ratio,3).tolist(),proportionsAgree=bool(np.abs(ratio).max()<=PROPORTION_LIMIT))
    return low_v,low_f,high_v,high_f,field,report
