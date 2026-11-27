"""Detail of the generator's full-resolution surface, kept as a tangent-space normal map (ADR-043 section 9).

Baked in the app's own frame: position-welded area normals and UV tangents (GeneratedMeshFrames.cpp), V down."""
import numpy as np
BAKE_SCALE=2          # baked at twice the map size, despeckled there, then averaged down
MEDIAN=5              # texels at the baked size; removes the generator's isolated speckles, keeps lines
WIDE=9                 # texels of the finished map
STEEP=.72             # encoded z: more than about 64 degrees from the surface
CAGE=.005             # search distance, share of the bounding diagonal

def frames(v,f,uv):
    """Per-vertex (normal, tangent, bitangent) exactly as GeneratedMeshFrames.cpp builds them.

    `f` is the app's triangle list. Native takes cross(E2,E1) of it as the outward normal, so the stored winding is
    clockwise seen from outside in the right-handed formula; the sign is measured here instead of assumed."""
    v=np.asarray(v,np.float64);f=np.asarray(f,np.int64);uv=np.asarray(uv,np.float64)
    e1=v[f[:,1]]-v[f[:,0]];e2=v[f[:,2]]-v[f[:,0]];face=np.cross(e1,e2)
    _,inverse=np.unique(v,axis=0,return_inverse=True);inverse=inverse.ravel()
    smooth=np.zeros((inverse.max()+1,3))
    for k in range(3):np.add.at(smooth,inverse[f[:,k]],face)
    if np.einsum('ij,ij->',v[f[:,0]],face)<0:smooth=-smooth          # always outward
    n=smooth[inverse];n/=np.maximum(np.linalg.norm(n,axis=1,keepdims=True),1e-12)
    d1=uv[f[:,1]]-uv[f[:,0]];d2=uv[f[:,2]]-uv[f[:,0]];det=d1[:,0]*d2[:,1]-d1[:,1]*d2[:,0];ok=np.abs(det)>1e-12
    x=np.zeros_like(e1);y=np.zeros_like(e1)
    x[ok]=(e1[ok]*d2[ok,1,None]-e2[ok]*d1[ok,1,None])/det[ok,None];y[ok]=(e2[ok]*d1[ok,0,None]-e1[ok]*d2[ok,0,None])/det[ok,None]
    t=np.zeros_like(v);b=np.zeros_like(v)
    for k in range(3):np.add.at(t,f[:,k],x);np.add.at(b,f[:,k],y)
    t-=n*np.sum(n*t,axis=1,keepdims=True);length=np.linalg.norm(t,axis=1,keepdims=True)
    other=np.where(np.abs(n[:,2:3])<.9,np.cross([0,0,1.],n),np.cross([0,1.,0],n));other/=np.maximum(np.linalg.norm(other,axis=1,keepdims=True),1e-12)
    t=np.where(length>1e-9,t/np.maximum(length,1e-12),other)
    c=np.cross(n,t);c*=np.where(np.sum(c*b,axis=1)<0,-1,1)[:,None]
    return n,t,c

def median(image,size,rows=256):
    """scipy.ndimage.median_filter(image, size) (mode 'reflect'), computed on the GPU: the same values, many times faster
    on a 4096 map (14 of NORA's 26 s of baking were three CPU median filters)."""
    import torch
    image=np.asarray(image,np.float32);h,w=image.shape;r=size//2
    # 'reflect' in scipy repeats the edge texel (d c b a | a b c d), numpy's 'symmetric'.
    rows_index=np.pad(np.arange(h),r,mode='symmetric');cols_index=np.pad(np.arange(w),r,mode='symmetric')
    with torch.inference_mode():
        x=torch.as_tensor(image).cuda()[torch.as_tensor(rows_index).cuda()][:,torch.as_tensor(cols_index).cuda()];out=torch.empty((h,w),dtype=torch.float32,device=x.device)
        for y in range(0,h,rows):
            window=x[y:min(h,y+rows)+2*r].unfold(0,size,1).unfold(1,size,1);out[y:y+window.shape[0]]=window.reshape(window.shape[0],w,-1).median(dim=-1).values
        result=out.cpu().numpy()
    return result

def bake(v,f,uv,high_v,high_f,resolution,timings=None):
    """Encoded normal map (H,W,3 in 0..1, row 0 = V 0) and a report. All geometry in the same frame and units."""
    import time,torch,comfy_extras.nodes_mesh_postprocess as MP,comfy.model_management as mm
    began=time.perf_counter();size=resolution*BAKE_SCALE
    v=np.asarray(v,np.float32);f=np.asarray(f,np.int64);uv=np.asarray(uv,np.float32)
    n,t,b=frames(v,f,uv)
    # ComfyUI's bake takes outward winding, a tangent and the bitangent's sign relative to cross(normal,tangent).
    a0,b0,c0=v[f[:,0]],v[f[:,1]],v[f[:,2]];lf=f if np.einsum('ij,ij->',a0.astype(np.float64),np.cross(b0,c0).astype(np.float64))>0 else f[:,::-1]
    sign=np.sign(np.sum(np.cross(n,t)*b,axis=1));sign[sign==0]=1
    with torch.inference_mode():
        hv=torch.as_tensor(np.asarray(high_v,np.float32)).cuda();hf=torch.as_tensor(np.asarray(high_f,np.int64)).cuda()
        if float((hv[hf[:,0]].double()*torch.linalg.cross(hv[hf[:,1]],hv[hf[:,2]]).double()).sum())<0:hf=hf.flip(1)
        hn=MP._compute_vertex_normals(hv,hf)
        image=MP._bake_normal_map(hv,hf,hn,v,np.ascontiguousarray(lf).astype(np.uint32),uv,torch.as_tensor(n,dtype=torch.float32),torch.as_tensor(np.column_stack([t,sign]),dtype=torch.float32),size,cage_distance=CAGE,ignore_backfaces=True)
    del hv,hf,hn;mm.soft_empty_cache()
    image=np.asarray(image,np.float32);image=np.stack([median(image[...,k],MEDIAN) for k in range(3)],-1)
    image=image.reshape(resolution,BAKE_SCALE,resolution,BAKE_SCALE,3).mean((1,3))
    # Gaps in the generator's surface (between slats) bake as dark dashes: a normal this far over is not relief.
    steep=image[...,2]<STEEP
    if steep.any():
        wide=np.stack([median(image[...,k],WIDE) for k in range(3)],-1);image[steep]=wide[steep]
        steep=image[...,2]<STEEP;image[steep]=[.5,.5,1.]
    vector=image*2-1;vector/=np.maximum(np.linalg.norm(vector,axis=-1,keepdims=True),1e-6)
    report=dict(bakeResolution=size,resolution=resolution,median=MEDIAN,seconds=round(time.perf_counter()-began,1),meanTiltDegrees=round(float(np.degrees(np.arccos(np.clip(vector[...,2],-1,1))).mean()),2))
    if timings is not None:timings['normalMap']=report['seconds']
    return vector*.5+.5,report

def combine(base,detail):
    """Reoriented blend of two encoded normal maps (the material's fine grain on top of the baked shape)."""
    t=base*2-1;t=t+np.array([0,0,1.],t.dtype);u=(detail*2-1)*np.array([-1,-1,1.],t.dtype)
    r=t*np.sum(t*u,axis=-1,keepdims=True)/np.maximum(t[...,2:3],1e-4)-u
    return r/np.maximum(np.linalg.norm(r,axis=-1,keepdims=True),1e-6)*.5+.5
