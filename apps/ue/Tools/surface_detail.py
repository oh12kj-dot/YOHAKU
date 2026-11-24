"""Independent estimated microsurface and nonperiodic material sampling.

Image spectra constrain grain direction/frequency, never signed height. Random
phase is deterministic; depth/roughness remain explicit hypotheses, not scans.
"""
from pathlib import Path
import hashlib,json
import numpy as np
from PIL import Image
from scipy.ndimage import gaussian_filter,map_coordinates

def separate_color(tile):
    tile=np.asarray(tile,float)
    low=gaussian_filter(tile,(max(8,len(tile)/12),max(8,len(tile)/12),0),mode='wrap')
    return np.clip(tile-low+np.median(tile.reshape(-1,3),axis=0),0,1)

def sample_nonperiodic(tile,coords,span,phase=(0,0)):
    """Four translated patches; no rotations/mirroring of directional grain."""
    variants=np.asarray(tile,float)
    if variants.ndim==3:variants=variants[None]
    tile=variants[0];q=np.asarray(coords,float)/span+phase
    cell=np.floor(q/.5).astype(np.int64);t=q/.5-cell;t=t*t*(3-2*t)
    mean=np.mean(variants,axis=(0,1,2));result=np.zeros((len(q),3));energy=np.zeros(len(q))
    for x,y in [(0,0),(1,0),(0,1),(1,1)]:
        c=cell+[x,y];h=np.sin(c@np.array([127.1,311.7])+17.13)*43758.5453
        h2=np.sin(c@np.array([269.5,183.3])+53.7)*22578.1459
        offset=np.column_stack([h-np.floor(h),h2-np.floor(h2)])
        p=(q+offset)*np.array([tile.shape[1],tile.shape[0]])
        choices=np.floor((h-np.floor(h))*len(variants)).astype(int);value=np.zeros((len(q),3))
        for i,variant in enumerate(variants):
            use=choices==i
            if use.any():value[use]=np.stack([map_coordinates(variant[:,:,k],p[use].T[::-1],order=1,mode='grid-wrap') for k in range(3)],axis=1)
        w=(t[:,0] if x else 1-t[:,0])*(t[:,1] if y else 1-t[:,1])
        result+=(value-mean)*w[:,None];energy+=w*w
    return np.clip(mean+result/np.maximum(np.sqrt(energy[:,None]),.1),0,1)

def microsurface(reference,side=512,strength=.055,seed=813,roughness=.58):
    if side!=512 or not 0<=strength<=.3:raise ValueError('Unsupported microsurface hypothesis')
    references=reference if isinstance(reference,list) else [reference];spectra=[]
    for ref in references:
        rgb=np.asarray(ref,float)
        if rgb.ndim!=3 or min(rgb.shape[:2])<32 or not np.isfinite(rgb).all():raise ValueError('Insufficient grain reference')
        gray=rgb.mean(2);gray-=gaussian_filter(gray,3,mode='wrap');spectrum=np.abs(np.fft.rfft2(gray))**2
        spectra.append(np.asarray(Image.fromarray(np.log1p(spectrum).astype(np.float32)).resize((side//2+1,side),Image.Resampling.BILINEAR)))
    # Fit only the frequency distribution. Photograph phase/shadows are discarded.
    spec=np.mean(spectra,axis=0)
    envelope=np.sqrt(np.expm1(np.maximum(0,spec)))
    fy=np.fft.fftfreq(side)[:,None];fx=np.fft.rfftfreq(side)[None,:]
    envelope*=np.clip(np.hypot(fx,fy)/.04,0,1);envelope[:,0]=0
    rng=np.random.default_rng(seed);noise=rng.normal(size=(side,side))
    phase=np.fft.rfft2(noise);phase/=np.maximum(abs(phase),1e-12)
    field=np.fft.irfft2(phase*envelope,s=(side,side));field/=max(float(field.std()),1e-9)
    gy,gx=np.gradient(field);length=max(float(np.sqrt(np.mean(gx*gx+gy*gy))),1e-9)
    n=np.dstack([-gx*strength/length,-gy*strength/length,np.ones_like(field)]);n/=np.linalg.norm(n,axis=2,keepdims=True)
    # Separate reflectance hypothesis, deliberately independent of albedo/height.
    r=gaussian_filter(rng.normal(size=(side,side)),1.4,mode='wrap');r/=max(float(r.std()),1e-9)
    rough=np.clip(roughness+.025*r,.18,.98)
    return n*.5+.5,rough

def verified_patches(out,plan):
    from PIL import ImageOps
    e=plan['analysis']['surfaceEvidence'];patches=[]
    for row in e.get('materialPatches',[]):
        source=next(s for s in e['sources'] if s['id']==row['sourceId']);path=Path(out)/source['file']
        if hashlib.sha256(path.read_bytes()).hexdigest()!=row['sourceSha256'] or source['sha256']!=row['sourceSha256'] or row['status']!='agent-verified-material-interior':raise ValueError('Material patch source mismatch')
        with Image.open(path) as im:
            im=ImageOps.exif_transpose(im).convert('RGB');box=row['roiPixels']
            if len(box)!=4 or any(type(v) is not int for v in box) or not 0<=box[0]<box[2]<=im.width or not 0<=box[1]<box[3]<=im.height:raise ValueError('Invalid material patch ROI')
            patch=np.asarray(im.crop(box),float)/255
        if hashlib.sha256(np.uint8(np.rint(patch*255)).tobytes()).hexdigest()!=row['sampleSha256']:raise ValueError('Material patch ROI bytes changed')
        patches.append(patch)
    return patches

def color_variants(tile,patches):
    # Different closeup magnifications/illumination must never become different
    # fabrics on one cushion. Normalize to a shared palette, then combine grain
    # everywhere; spatial variation comes from translated shared-material patches.
    base=separate_color(tile);mean=np.mean(base,axis=(0,1));result=[]
    target=np.sort(base.reshape(-1,3),axis=0)
    for patch in patches:
        data=np.asarray(Image.fromarray(np.uint8(np.rint(patch*255))).resize((len(tile),len(tile)),Image.Resampling.LANCZOS),float)/255
        data=separate_color(data)
        flat=data.reshape(-1,3)
        for channel in range(3):
            order=np.argsort(flat[:,channel],kind='stable');flat[order,channel]=target[:,channel]
        for k in range(16):
            a=.5*(1-k/16);left=data[:,k].copy();right=data[:,-1-k].copy();data[:,k]=left*(1-a)+right*a;data[:,-1-k]=right*(1-a)+left*a
            top=data[k].copy();bottom=data[-1-k].copy();data[k]=top*(1-a)+bottom*a;data[-1-k]=bottom*(1-a)+top*a
        data[-1]=data[0];data[:,-1]=data[:,0];result.append(data)
    if not result:return [base]
    shared=.65*(base-mean)+.35*(np.mean(result,axis=0)-mean)
    shared*=np.std(base,axis=(0,1))/np.maximum(np.std(shared,axis=(0,1)),1e-6)
    return [np.clip(shared+mean,0,1)]

def write_detail(out,plan,mask,patches=None):
    out=Path(out);e=plan['analysis']['surfaceEvidence'];close=e.get('closeupMaterial')
    if not close:raise ValueError('A verified closeup is required for detailed material')
    source=next(s for s in e['sources'] if s['id']==close['sourceId']);path=out/source['file']
    if hashlib.sha256(path.read_bytes()).hexdigest()!=source['sha256']:raise ValueError('Detail source bytes changed')
    from PIL import ImageOps
    with Image.open(path) as im:patch=np.asarray(ImageOps.exif_transpose(im).convert('RGB').crop(close['roiPixels']),float)/255
    if hashlib.sha256(np.uint8(np.rint(patch*255)).tobytes()).hexdigest()!=close['sampleSha256']:raise ValueError('Detail ROI bytes changed')
    sheen=e.get('materialGroups',{}).get('result',{}).get('sheen','unknown')
    normal,rough=microsurface([patch]+(patches or []),roughness={'matte':.7,'satin':.52,'glossy':.32,'unknown':.65}[sheen])
    maps={}
    for role,name,data in [('detailNormal','detail-normal.png',normal),('detailRoughness','detail-roughness.png',rough),('detailMask','detail-mask.png',mask[::-1])]:
        Image.fromarray(np.uint8(np.rint(np.clip(data,0,1)*255))).save(out/name)
        maps[role]=dict(file=name,sha256=hashlib.sha256((out/name).read_bytes()).hexdigest(),width=data.shape[1],height=data.shape[0])
    return dict(version=1,maps=maps,tiling=24.,normalStrength=1.,roughnessStrength=1.,sourceId=close['sourceId'],sourceSha256=source['sha256'],roiPixels=close['roiPixels'],sampleSha256=close['sampleSha256'],status='spectrum-conditioned-statistical-estimate-not-measured',implementationHash=hashlib.sha256(Path(__file__).read_bytes()).hexdigest())
