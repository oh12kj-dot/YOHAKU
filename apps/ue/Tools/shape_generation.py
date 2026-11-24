"""Single-photo furniture shape: TRELLIS.2 (512) -> surface rebuild at 256 -> 50,000 faces, plus the original
surface for the normal map (ADR-043 section 9). The same settings for every product."""
import time
import numpy as np
import comfy_runtime
GENERATOR='TRELLIS.2';RESOLUTION=512;REMESH=256;MAX_FACES=50000;TARGET_FACES=49000   # closing holes adds a few hundred
SEEDS=dict(structure=56,shape=42)
# Connected pieces below these shares of the largest piece's surface AND bounding diagonal are cut-out crumbs.
CRUMB_AREA=.002;CRUMB_SPAN=.06
SHREDDED=1.9                  # wrapped surface against its bounding box (sound products: 0.3-1.6)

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

def trellis(rgba,profile,status=lambda text:None,timings=None,attempt=0):
    """Raw (vertices, faces) tensors in the model frame (Y up). `attempt` changes the random seeds."""
    timings={} if timings is None else timings
    comfy_runtime.start(profile)
    import torch,nodes,comfy.sd,comfy.utils
    import comfy_extras.nodes_trellis2 as T2,comfy_extras.nodes_custom_sampler as CS,comfy_extras.nodes_model_advanced as MA
    from comfy import clip_vision
    with torch.inference_mode():
        def load():
            model=comfy.sd.load_diffusion_model(str(comfy_runtime.verified_path(profile,'shape')))
            vae=comfy.sd.VAE(sd=comfy.utils.load_torch_file(str(comfy_runtime.verified_path(profile,'shapeVae'))));vae.throw_exception_if_invalid()
            return model,vae,clip_vision.load(str(comfy_runtime.verified_path(profile,'shapeVision')))
        status('形の生成モデルを読み込んでいます');model,vae,vision=_log(timings,'load',load)
        interval=lambda start:CS.CFGOverride.execute(model,1.,start,1.).args[0]
        structure_model=MA.ModelSamplingSD3().patch(MA.RescaleCFG().patch(interval(.667),.7)[0],5.)[0]
        shape_model=MA.RescaleCFG().patch(interval(.769),.5)[0]
        sample=lambda m,seed,steps,p,q,latent:nodes.common_ksampler(m,seed,steps,7.5,'euler','normal',p,q,latent)[0]
        status('写真から立体の形を生成しています')
        p,q=_log(timings,'conditioning',lambda:T2.Trellis2Conditioning.execute(vision,square(rgba)).args)
        s0=_log(timings,'structure',lambda:sample(structure_model,SEEDS['structure']+attempt,12,p,q,T2.EmptyTrellis2LatentStructure.execute(1).args[0]))
        fine=_log(timings,'structureDecode',lambda:T2.VaeDecodeStructureTrellis2.execute(s0,vae,'64').args[0])
        product=without_floor(fine.data[0].bool().cpu().numpy());timings['floorRemoved']=product is not None
        # The ordinary path is the node's own 32-cell decode: the same 64-cell structure, max-pooled.
        voxels=type(fine)(torch.nn.functional.max_pool3d(fine.data[:,None],2,2,0)[:,0] if product is None else torch.from_numpy(product)[None].to(fine.data))
        p1,q1,latent=T2.Trellis2ShapeStage.execute(p,q,voxels).args
        s1=_log(timings,'shape',lambda:sample(shape_model,SEEDS['shape']+attempt,20,p1,q1,latent))
        mesh,_=_log(timings,'shapeDecode',lambda:T2.VaeDecodeShapeTrellis.execute(s1,vae).args)
        v=mesh.vertices[0].float().cpu();f=mesh.faces[0].long().cpu()
        del mesh,model,vae,vision,structure_model,shape_model,p,q,p1,q1,latent,s0,s1,voxels
    comfy_runtime.release()
    if len(f)<1000 or not bool(torch.isfinite(v).all()):raise ValueError('形の生成結果が空です。')
    return v,f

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

def rebuild(v,f,timings=None):
    """Light surface from TRELLIS.2's double-layered one. Returns (vertices, faces, report) as NumPy arrays."""
    timings={} if timings is None else timings
    import torch,comfy_extras.nodes_mesh_postprocess as MP
    with torch.inference_mode():
        gv,gf=v.cuda().float(),f.cuda().long()
        wrap=lambda band:MP.remesh_narrow_band_dc(gv,gf,resolution=REMESH,scale=(REMESH+3)/REMESH,center=torch.zeros(3,device='cuda'),colors=None,band=band,project_back=.9,qef=False,sign_mode='udf',drop_inverted_components=True,drop_enclosed_components=True)
        area=lambda p,t:float(torch.linalg.cross(p[t[:,1]]-p[t[:,0]],p[t[:,2]]-p[t[:,0]]).norm(dim=1).sum()/2)
        a,b,_=_log(timings,'remesh',lambda:wrap(1.));span=gv.max(0).values-gv.min(0).values;box=2*float(span[0]*span[1]+span[1]*span[2]+span[2]*span[0]);band=1.;first=area(a,b.long())
        if first>SHREDDED*box:
            # The generator left gaps wider than the wrap in a large smooth surface: the wrap fell through and shredded it.
            c,d,_=_log(timings,'remeshWide',lambda:wrap(2.))
            if area(c,d.long())<first*.6:a,b,band=c,d,2.
            del c,d
        del gv,gf
        out=_log(timings,'decimate',lambda:MP.qem_decimate_simplify(a,b,TARGET_FACES,colors=None,config=MP.QEMConfig()))
        rv,rf=out[0].float().cpu().numpy().astype(np.float64),out[1].long().cpu().numpy();del a,b,out
    comfy_runtime.release()
    face,area,span=pieces(rv,rf);main=int(np.argmax(area))
    drop=(area<area[main]*CRUMB_AREA)&(span<span[main]*CRUMB_SPAN)
    kept=rf[~drop[face]];used=np.unique(kept);index=np.full(len(rv),-1);index[used]=np.arange(len(used));rv,rf=rv[used],index[kept]
    before=open_edges(rf);rf=close_holes(rv,rf);after=open_edges(rf)
    report=dict(band=band,areaToBox=round(first/box,2),faces=len(rf),vertices=len(rv),droppedPieces=int(drop.sum()),pieces=int((~drop).sum()),openEdgesBefore=before[0],openEdges=after[0],nonManifoldEdges=after[1])
    return rv,rf,report

def to_editor(v,f):
    """TRELLIS.2 frame (Y up, front toward +Z) -> editor frame (Z up, front toward +Y, positive volume)."""
    v=np.asarray(v,np.float64)[:,[0,2,1]];f=np.asarray(f)
    a,b,c=v[f[:,0]],v[f[:,1]],v[f[:,2]]
    if np.einsum('ij,ij->',a,np.cross(b,c))<0:f=f[:,::-1]
    return v,np.ascontiguousarray(f)

# --- one product -------------------------------------------------------------------------------------------------
ATTEMPTS=3                    # other random seeds are tried only when the shape does not match its own photo
GOOD_IOU=.9
PROPORTION_LIMIT=.15          # |log| difference from the listed proportions that is reported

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

def generate(rgba,profile,dims,out,status=lambda text:None):
    """(vertices, faces, high vertices, high faces, report) in the editor frame, front toward +Y, one common scale."""
    from mesh_photo_camera import fit_mesh
    from photo_preparation import normalized_foreground
    photo,_=normalized_foreground(rgba,1024);tries=[];best=None
    for attempt in range(ATTEMPTS):
        timings={};raw_v,raw_f=trellis(rgba,profile,status,timings,attempt)
        status('形の表面を整えています');rv,rf,mesh_report=rebuild(raw_v,raw_f,timings);low_v,low_f=to_editor(rv,rf)
        pose=_log(timings,'camera',lambda:fit_mesh(photo,upright(low_v),low_f,azimuth_limit=180,prefer_near=True,accept_outer=True))
        iou=float(pose.get('fullMeshSilhouetteIoU') or pose.get('metrics',{}).get('iou') or 0)
        tries.append(dict(attempt=attempt,accepted=bool(pose['accepted']),reason=pose['reason'],iou=round(iou,4),azimuthDegrees=pose.get('azimuthDegrees'),timings=timings,mesh=mesh_report))
        fits=bool(pose['accepted']) and not pose.get('openingsDiffer');rank=(fits,bool(pose['accepted']),iou)
        if best is None or rank>best[0]:best=(rank,raw_v,raw_f,low_v,low_f,pose,attempt)
        if fits and iou>=min(GOOD_IOU,pose.get('iouFloor',1)+.04):break
        if attempt+1<ATTEMPTS:status('形が写真と合わないため、別の候補を生成しています')
    _,raw_v,raw_f,low_v,low_f,pose,attempt=best
    high_v,high_f=to_editor(raw_v.numpy(),raw_f.numpy())
    span=np.ptp(low_v,axis=0);turn=turns(pose.get('azimuthDegrees',0.),span,dims);low_v,high_v=rotate(low_v,turn),rotate(high_v,turn);span=np.ptp(low_v,axis=0)
    ratio=np.log(span/np.asarray(dims,float));ratio-=np.median(ratio)
    report=dict(generator=GENERATOR,resolution=RESOLUTION,remesh=REMESH,targetFaces=MAX_FACES,chosenAttempt=attempt,attempts=tries,quarterTurns=turn,
        matchesPhoto=bool(pose['accepted']),openingsDiffer=bool(pose.get('openingsDiffer')),photoIoU=round(best[0][2],4),photoReason=pose['reason'],
        proportionLogDifference=np.round(ratio,3).tolist(),proportionsAgree=bool(np.abs(ratio).max()<=PROPORTION_LIMIT))
    return low_v,low_f,high_v,high_f,report
