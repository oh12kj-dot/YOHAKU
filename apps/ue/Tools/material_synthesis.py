"""Photo-sampled material synthesis. Furniture photographs are never used as UV images."""
from pathlib import Path
import hashlib,json,os
import numpy as np
from PIL import Image,ImageOps
from scipy.ndimage import distance_transform_edt,gaussian_filter

MODE='photo-sampled-material-v1'
KINDS=('fabric','leather','wood','metal','plastic','glass','other')
PARAMETERS={'fabric':(.88,0.,.14,180.),'leather':(.5,0.,.1,180.),'wood':(.52,0.,.08,300.),
    'metal':(.28,.9,.015,180.),'plastic':(.42,0.,.025,180.),
    'glass':(.12,0.,.005,180.),'other':(.65,0.,.04,180.)}

# Texel-space relief from photographed luminance detail (dark creases read as recesses).
MISSED_MATERIAL_DELTA_E=25.
# ADR-037: cloth sheen weight written to the metallic map's G channel (R stays metallic). The Native
# material uses saturate(G-R), so older grey-scale maps (G==R) render exactly as before.
SHEEN={'fabric':1.}
# Visible leather and wood are glossier where the delit photo is lighter (wear, polished grain).
GLOSS_FROM_LIGHTNESS={'leather':.35,'wood':.15}
AMBIGUOUS_OPTICAL_PENALTY=.02
PHOTO_RELIEF={'fabric':1.6,'leather':1.0,'wood':.5,'metal':.2,'plastic':.4,'glass':0.,'other':.8}

def interior_patch(rgb,alpha,box,strict_roi=False):
    """Find a wholly foreground, single-colour-family square within a proposed ROI."""
    from scipy.cluster.vq import kmeans2
    rgb=np.asarray(rgb,np.float32);alpha=np.asarray(alpha)
    if rgb.ndim!=3 or rgb.shape[2]!=3 or alpha.shape!=rgb.shape[:2]:raise ValueError('Invalid material image')
    h,w=alpha.shape
    if len(box)!=4 or any(type(x) is not int or not 0<=x<=1000 for x in box) or box[0]>=box[2] or box[1]>=box[3]:raise ValueError('Invalid material sample region')
    x0,y0,x1,y1=[round(v*(w if i%2==0 else h)/1000) for i,v in enumerate(box)]
    crop=rgb;mask=alpha>.98
    roi=np.zeros(mask.shape,bool);roi[y0:y1,x0:x1]=True
    if np.sum(mask&roi)<256:raise ValueError('素材の内側の画素が不足しています。')
    smooth=gaussian_filter(crop,(2,2,0));chroma=smooth/np.maximum(np.sum(smooth,axis=2,keepdims=True),.03)
    values=chroma[mask];step=max(1,len(values)//4096)
    # A broad VLM rectangle may contain both a leg and background or upholstery.
    # Alpha removes background; deterministic colour groups isolate a material interior.
    sample=values[::step];count=min(3,len(np.unique(sample,axis=0)))
    centers,_=kmeans2(sample,count,minit='++',seed=42,iter=12)
    labels=np.argmin(np.sum((chroma[:,:,None,:]-centers)**2,axis=3),axis=2)
    anchor=max(range(count),key=lambda k:np.sum(mask&roi&(labels==k)))
    family=np.linalg.norm(centers-centers[anchor],axis=1)<.12
    region=mask&family[labels]
    if strict_roi:
        region &= roi
    light=gaussian_filter(crop@np.array([.2126,.7152,.0722]),3)
    # The original ROI may itself be in shadow. Search the SAME colour family,
    # retaining only its brighter middle range; never copy the dark cushion edge.
    region &= (light>=np.quantile(light[region],.4))&(light<=np.quantile(light[region],.95))
    gy,gx=np.gradient(light)
    # Two wooden faces can share colour yet meet at a photographed hard edge.
    # Keep that macro boundary out of the source pattern, just as the silhouette.
    edge_limit=max(.003,float(np.median(light[region]))*.01)
    region &= np.hypot(gx,gy)<edge_limit
    best=None
    for orientation in (0,1):
        # Padding is essential: an ROI boundary is not evidence of safe foreground.
        distances=distance_transform_edt(np.pad(region,1))[1:-1,1:-1]
        y,x=np.unravel_index(np.argmax(distances),distances.shape)
        half=min(64,int(distances[y,x]/np.sqrt(2))-1)
        if half<4:continue
        hx=hy=half
        # Long boards and narrow legs provide useful rectangular grain samples.
        for extent in range(half+1,65):
            xx,yy=(extent,half) if orientation==0 else (half,extent)
            if x-xx<0 or y-yy<0 or x+xx>w or y+yy>h or not region[y-yy:y+yy,x-xx:x+xx].all():break
            hx,hy=xx,yy
        patch=crop[y-hy:y+hy,x-hx:x+hx]
        light=patch@np.array([.2126,.7152,.0722])
        smooth=gaussian_filter(light,max(2,half/5))
        variation=float(np.ptp(smooth))
        # Prefer a large interior with little baked lighting; reject near black/glare.
        if np.median(light)<.015 or np.median(light)>.97 or variation>.20:continue
        score=hx*hy/(1+variation*20)
        if best is None or score>best[0]:best=(score,patch,[x-hx,y-hy,x+hx,y+hy])
    if best is None:raise ValueError('背景・境界・強い陰影を除いた素材サンプルを確保できません。')
    return best[1],[int(v) for v in best[2]]

def seamless_tile(patch,size=256):
    """Flatten lighting and quilt overlapping source patches without mirrored grain."""
    patch=np.asarray(patch,np.float32)
    if patch.ndim!=3 or patch.shape[2]!=3 or min(patch.shape[:2])<8 or not np.isfinite(patch).all():raise ValueError('Invalid texture sample')
    mean=np.median(patch.reshape(-1,3),axis=0)
    illumination=gaussian_filter(patch,(max(2,patch.shape[0]/8),max(2,patch.shape[1]/8),0))
    albedo=np.clip(patch-illumination+mean,0,1)
    bh,bw=min(48,patch.shape[0]),min(48,patch.shape[1]);oh,ow=max(2,bh//4),max(2,bw//4)
    tile=np.zeros((size+bh,size+bw,3),np.float32);filled=np.zeros(tile.shape[:2],bool);rng=np.random.default_rng(42)
    def cut(error):
        cost=error.copy();parents=np.zeros(error.shape,np.int16)
        for y in range(1,len(error)):
            previous=np.pad(cost[y-1],1,constant_values=np.inf)
            choices=np.stack((previous[:-2],previous[1:-1],previous[2:]))
            offset=np.argmin(choices,axis=0)-1;parents[y]=np.arange(error.shape[1])+offset
            cost[y]+=np.min(choices,axis=0)
        seam=np.zeros(len(error),np.int32);seam[-1]=int(np.argmin(cost[-1]))
        for y in range(len(error)-2,-1,-1):seam[y]=parents[y+1,seam[y+1]]
        return np.arange(error.shape[1])[None,:]>=seam[:,None]
    for y in range(0,size,bh-oh):
      for x in range(0,size,bw-ow):
        target=tile[y:y+bh,x:x+bw];known=filled[y:y+bh,x:x+bw]
        best=None
        for _ in range(32):
            sy=int(rng.integers(0,albedo.shape[0]-bh+1));sx=int(rng.integers(0,albedo.shape[1]-bw+1))
            candidate=albedo[sy:sy+bh,sx:sx+bw];error=float(np.sum((candidate[known]-target[known])**2))
            if best is None or error<best[0]:best=(error,candidate)
        candidate=best[1];take=np.ones((bh,bw),bool)
        difference=np.sum((target-candidate)**2,axis=2)
        if x:take[:,:ow]&=cut(difference[:,:ow])
        if y:take[:oh]&=cut(difference[:oh].T).T
        target[take]=candidate[take];filled[y:y+bh,x:x+bw]=True
    tile=tile[:size,:size]
    # Blend only the outer seam bands; do not mirror or cross-fade the whole grain pattern.
    band=min(12,size//8)
    for i in range(band):
        weight=.5*(1-i/band)
        first=tile[:,i].copy();last=tile[:,-1-i].copy()
        tile[:,i]=first*(1-weight)+last*weight;tile[:,-1-i]=last*(1-weight)+first*weight
        first=tile[i].copy();last=tile[-1-i].copy()
        tile[i]=first*(1-weight)+last*weight;tile[-1-i]=last*(1-weight)+first*weight
    # Explicit periodic boundary conditions for all maps sampled with wrap.
    tile[:,-1]=tile[:,0];tile[-1]=tile[0]
    return tile

MATERIAL_ANSWER_TOKENS=900
MATERIAL_ATTEMPTS=((1024,1024),(768,None))
# Material words in the product and variant names (Japanese retail and English).
TEXT_MATERIALS=(('leather',('レザー','革','ＰＵ','合皮','leather')),('wood',('オーク','ウォールナット','ウォルナット','チーク','ビーチ','アッシュ','パイン','チェリー','メープル','無垢','突板','木製','天然木','oak','walnut','wood','teak','beech')),
    ('metal',('スチール','アイアン','アルミ','ステンレス','steel','iron','metal')),('fabric',('ファブリック','布','リネン','コットン','ウール','ポリエステル','fabric','linen','cotton','wool','boucle','ブークレ')),
    ('glass',('ガラス','glass')))
def text_material(job):
    source=job.get('source',{});variant=next((v for v in source.get('variants',[]) if v.get('id')==job.get('variantId')),{})
    text=(str(source.get('name',''))+' '+str(variant.get('name',''))).lower()
    found=[(text.find(w.lower()),kind) for kind,words in TEXT_MATERIALS for w in words if w.lower() in text]
    return min(found)[1] if found else None
GRAIN_ANISOTROPY=1.3
# Natural wood and bare/plated metal lie in these CIELAB hue bands unless near-neutral (white oak, black steel).
# A sample of such a kind outside its band that shares its hue with another material's sample was taken from
# that other material (a 'wood' box on a blue seat), and is re-sampled from a plausible colour family.
HUE_BANDS={'wood':(20.,110.),'metal':(40.,110.)}
NEUTRAL_CHROMA={'wood':12.,'metal':25.}
SAME_HUE_DEGREES=30.
CLUSTER_MIN_FRACTION=.005

def hue_chroma(rgb):
    from multiview_photos import srgb_to_lab
    lab=srgb_to_lab(np.clip(np.atleast_2d(np.asarray(rgb,np.float64)),0,1))
    return lab,np.degrees(np.arctan2(lab[:,2],lab[:,1]))%360,np.hypot(lab[:,1],lab[:,2])

def plausible(kind,rgb):
    if kind not in HUE_BANDS:return True
    _,h,c=hue_chroma(rgb);lo,hi=HUE_BANDS[kind]
    return bool(c[0]<NEUTRAL_CHROMA[kind] or lo<=h[0]<=hi)

def same_hue(a,b):
    _,h,c=hue_chroma(np.array([a,b],np.float64))
    if c.min()<10:return False            # near-neutral colours carry no hue evidence
    d=abs(h[0]-h[1])%360
    return bool(min(d,360-d)<SAME_HUE_DEGREES)

def mask_patch(rgb,mask,max_half=64):
    """Largest square wholly inside one colour family of the foreground."""
    distances=distance_transform_edt(np.pad(mask,1))[1:-1,1:-1];y,x=np.unravel_index(np.argmax(distances),distances.shape)
    half=min(max_half,int(distances[y,x]/np.sqrt(2))-1)
    if half<4:return None
    box=[int(x-half),int(y-half),int(x+half),int(y+half)]
    return rgb[box[1]:box[3],box[0]:box[2]],box

def resample(kind,rgb,alpha,others):
    """A sample for `kind` from the largest foreground colour family that is plausible for it and is not
    another material's colour. None when the photo has no such family."""
    from scipy.cluster.vq import kmeans2
    from scipy.ndimage import binary_opening
    fg=alpha>.98
    if fg.sum()<256:return None
    lab,_,_=hue_chroma(rgb[fg]);features=lab*np.array([.5,1,1])
    step=max(1,len(features)//20000);count=min(5,len(np.unique(features[::step].round(1),axis=0)))
    if count<2:return None
    centers,_=kmeans2(features[::step],count,minit='++',seed=42,iter=20)
    labels=np.argmin(np.sum((features[:,None,:]-centers[None])**2,axis=2),axis=1)
    best=None
    for k in range(count):
        members=labels==k;fraction=members.mean()
        if fraction<CLUSTER_MIN_FRACTION:continue
        colour=np.median(rgb[fg][members],axis=0)
        if not plausible(kind,colour) or any(same_hue(colour,o) for o in others):continue
        if best is None or fraction>best[0]:best=(fraction,k,colour)
    if best is None:return None
    mask=np.zeros(alpha.shape,bool);mask[fg]=labels==best[1];mask=binary_opening(mask,iterations=1)
    found=mask_patch(rgb,mask)
    if found is None:
        return dict(kind=kind,samplePixels=[],sampleSha256='',meanRgb=best[2].tolist(),tileScaleMm=PARAMETERS[kind][3],
            status='colour-estimate-insufficient-sample',resampled='plausible-colour-family')
    patch,box=found
    return dict(kind=kind,samplePixels=box,sampleSha256=hashlib.sha256(np.uint8(np.rint(patch*255)).tobytes()).hexdigest(),
        meanRgb=np.median(patch.reshape(-1,3),axis=0).tolist(),tileScaleMm=PARAMETERS[kind][3],status='observed-interior-sample',resampled='plausible-colour-family')

MISSING_MIN_FRACTION=.02    # share of the product's pixels: a part (thin legs are ~4%), not a knot or a label
MISSING_CHROMA_DISTANCE=20. # Lab a*b* distance from every identified material: another colour, not its shadow
MISSING_MIN_REGION=.005     # the largest connected region of it, share of the product's pixels
DARK_LIGHTNESS=28.;DARK_CHROMA=9.;DARK_SHARE=.01;DARK_REGION=.003
def add_dark_parts(samples,rgb,fg,rejected):
    """Thin black legs and frames are too narrow for the answer's sample box (LUNAM, TRON) and, beside a pale material,
    too close in colour direction to count as another colour family."""
    from scipy.ndimage import binary_opening,label as connected
    if len(samples)>=4 or np.min(hue_chroma(np.array([s['meanRgb'] for s in samples],np.float64))[0][:,0])<DARK_LIGHTNESS+14:return samples
    lab,_,chroma=hue_chroma(rgb[fg].astype(np.float64));colour=rgb[fg];saturation=1-colour.min(1)/np.maximum(colour.max(1),.01)
    # Black paint is neutral; the deep shadow of leather or wood keeps its hue even when almost black.
    dark=(lab[:,0]<DARK_LIGHTNESS)&(chroma<DARK_CHROMA)&(saturation<.4)
    if dark.mean()<DARK_SHARE:return samples
    mask=np.zeros(fg.shape,bool);mask[fg]=dark;mask=binary_opening(mask,iterations=1);regions,count=connected(mask)
    if not count or np.max(np.bincount(regions.ravel())[1:])<DARK_REGION*fg.sum():return samples
    rejected.append(dict(kind='other',reason='added: dark neutral part missing from the material answer',share=round(float(dark.mean()),3)))
    return samples+[dict(kind='other',samplePixels=[],sampleSha256='',meanRgb=np.median(rgb[mask],axis=0).tolist(),tileScaleMm=PARAMETERS['other'][3],
        status='colour-estimate-insufficient-sample',added='colour-family-missing-from-answer')]

def add_missing_families(samples,rgb,alpha,job,rejected):
    """ADR-040: the material answer can miss a whole part (Vert FIKA: one 'wood' sample taken on the light grey top;
    the oak legs were never identified, and the generated legs took the grey with patches of photographed oak).
    Product pixels whose colour (not just lightness) matches no identified material, when they form real regions,
    become a material of their own. A clearly wood-coloured one takes the 'wood' label from a near-colourless sample
    labelled wood (a grey or white top is paint or laminate)."""
    from scipy.ndimage import binary_opening,label as connected
    fg=alpha>.98
    if fg.sum()<256 or not samples:return samples
    samples=add_dark_parts(samples,rgb,fg,rejected)
    lab,_,_=hue_chroma(rgb[fg])
    known=hue_chroma(np.array([s['meanRgb'] for s in samples],np.float64))[0]
    far=np.min(np.linalg.norm(lab[:,None,1:]-known[None,:,1:],axis=2),axis=1)>=MISSING_CHROMA_DISTANCE
    if far.mean()<MISSING_MIN_FRACTION:return samples
    mask=np.zeros(alpha.shape,bool);mask[fg]=far;mask=binary_opening(mask,iterations=1)
    regions,count=connected(mask)
    if not count or np.max(np.bincount(regions.ravel())[1:])<MISSING_MIN_REGION*fg.sum():return samples
    colour=np.median(rgb[mask],axis=0)
    if shadow_of(colour,samples):
        rejected.append(dict(kind='other',reason='dark-region-is-shadow-of-identified-material'));return samples
    _,_,c=hue_chroma(colour[None].astype(np.float64))
    woody=plausible('wood',colour) and c[0]>=NEUTRAL_CHROMA['wood']
    samples=[dict(s) for s in samples]
    if woody:
        for s in samples:
            if s['kind']=='wood' and hue_chroma(np.array([s['meanRgb']],np.float64))[2][0]<NEUTRAL_CHROMA['wood']:
                s['kind']='other';s['relabelled']='colourless-wood-sample-beside-wood-coloured-part';s['tileScaleMm']=PARAMETERS['other'][3]
    kind='wood' if woody else 'other'
    if any(s['kind']==kind for s in samples):
        kind=next((k for k in ('other','wood') if not any(s['kind']==k for s in samples) and (k=='other' or plausible(k,colour))),None)
        if kind is None:return samples
    found=mask_patch(rgb,mask)
    if found is None:
        samples.append(dict(kind=kind,samplePixels=[],sampleSha256='',meanRgb=colour.tolist(),tileScaleMm=PARAMETERS[kind][3],
            status='colour-estimate-insufficient-sample',added='colour-family-missing-from-answer'))
    else:
        patch,box=found
        samples.append(dict(kind=kind,samplePixels=box,sampleSha256=hashlib.sha256(np.uint8(np.rint(patch*255)).tobytes()).hexdigest(),
            meanRgb=np.median(patch.reshape(-1,3),axis=0).tolist(),tileScaleMm=PARAMETERS[kind][3],status='observed-interior-sample',
            added='colour-family-missing-from-answer'))
    rejected.append(dict(kind=kind,reason='added: photographed colour family missing from the material answer',share=round(float(far.mean()),3)))
    return samples

SAME_CELL=.012;SAME_REACH=.15;SAME_VOTES=48;SAME_SHARE=.8
def same_surface(labels,points,normals,known_points,known_normals,known_labels,size,count):
    """Unseen texels whose photographed neighbours on the same smooth surface nearly all show one material take it: the
    back of a cushion beside a wooden backrest stays cloth although the wood is nearer."""
    from scipy.spatial import cKDTree
    if count<2 or len(known_labels)<500 or not len(labels):return labels
    step=max(1,len(known_labels)//150000);kp,kn,kl=known_points[::step],known_normals[::step],known_labels[::step]
    cell=np.column_stack([np.floor(points/(SAME_CELL*size)).astype(np.int64),np.rint(normals).astype(np.int64)])
    _,first,inverse=np.unique(cell,axis=0,return_index=True,return_inverse=True);inverse=inverse.ravel()
    distance,near=cKDTree(kp).query(points[first],k=SAME_VOTES*2,workers=-1,distance_upper_bound=SAME_REACH*size)
    ok=np.isfinite(distance);near=np.where(ok,near,0);ok&=np.einsum('ij,ikj->ik',normals[first],kn[near])>.6
    votes=np.zeros((len(first),count),np.int32);row,col=np.where(ok);np.add.at(votes,(row,kl[near[row,col]]),1)
    total=votes.sum(1);best=np.argmax(votes,axis=1);sure=(total>=SAME_VOTES//2)&(votes[np.arange(len(first)),best]>=SAME_SHARE*total)
    out=labels.copy();take=sure[inverse];out[take]=best[inverse][take];return out

DOUBT_SHARE=.3;DOUBT_REACH=.06;DOUBT_VOTES=12
def settle_doubtful(labels,distances,points,centres):
    """A texel whose colour lies between two materials (the shaded rim of a pale seat beside oak) takes the material of
    the clear texels around it instead of deciding alone."""
    from scipy.spatial import cKDTree
    if distances.shape[1]<2 or len(labels)<100:return labels
    order=np.argsort(distances,axis=1)[:,:2];rows=np.arange(len(labels));margin=distances[rows,order[:,1]]-distances[rows,order[:,0]]
    apart=np.sum((centres[order[:,0]]-centres[order[:,1]])**2,axis=1);clear=margin>DOUBT_SHARE*np.maximum(apart,1e-6)
    doubtful=np.flatnonzero(~clear)
    if not len(doubtful) or clear.sum()<100:return labels
    source=np.flatnonzero(clear);source=source[::max(1,len(source)//200000)];reach=DOUBT_REACH*float(np.max(np.ptp(points,axis=0)))
    distance,near=cKDTree(points[source]).query(points[doubtful],k=DOUBT_VOTES,workers=-1,distance_upper_bound=reach)
    ok=np.isfinite(distance);votes=np.zeros((len(doubtful),distances.shape[1]),np.int32);near=np.where(ok,near,0)
    for k in range(DOUBT_VOTES):np.add.at(votes,(np.flatnonzero(ok[:,k]),labels[source[near[ok[:,k],k]]]),1)
    out=labels.copy();some=votes.sum(1)>=DOUBT_VOTES//2;out[doubtful[some]]=np.argmax(votes[some],axis=1);return out

SAME_COLOUR=8.      # CIELAB: two samples this close cannot be told apart on the surface
def merge_same_colour(samples,rejected):
    """Two kinds sampled from one surface (a white mattress as 'fabric' and 'other', a wood box drawn on beige cloth)
    split it into patches. Keep the more plausible: not 'other', then not a near-colourless 'wood', then the first."""
    from multiview_photos import srgb_to_lab
    lab=lambda s:srgb_to_lab(np.asarray(s['meanRgb'],np.float64)[None])[0]
    def doubt(s):return (s['kind']=='other')*4+(s['kind']=='wood' and np.hypot(*lab(s)[1:])<NEUTRAL_CHROMA['wood']*1.6)*2+samples.index(s)*.01
    # A colour without a texture patch, from an answered box too narrow to sample, is the weakest evidence (KAINO: a wood
    # frame's box that caught a pale edge). A part found by its colour ('added') is not.
    weak=lambda s:not s['samplePixels'] and not s.get('added')
    kept=[]
    for s in sorted(samples,key=lambda s:doubt(s)+weak(s)*8):
        twin=next((o for o in kept if np.linalg.norm(lab(o)-lab(s))<SAME_COLOUR*(2 if weak(s) and not weak(o) else 1)),None)
        if twin is None:kept.append(s)
        else:rejected.append(dict(kind=s['kind'],reason='same-colour-as-'+twin['kind']))
    return [s for s in samples if any(s is k for k in kept)]

SHADOW_HUE=30.;SHADOW_CHROMA=8.;SHADOW_LIGHTNESS=28.     # a dark wood part (walnut) is lighter than this
def shadow_of(colour,samples):
    """A dark patch with the hue of an identified material is that material in shadow (the apron under a tabletop)."""
    from multiview_photos import srgb_to_lab
    lab=lambda c:srgb_to_lab(np.asarray(c,np.float64)[None])[0]
    a=lab(colour)
    if np.hypot(a[1],a[2])<SHADOW_CHROMA or a[0]>SHADOW_LIGHTNESS:return False
    for s in samples:
        b=lab(s['meanRgb'])
        if np.hypot(b[1],b[2])<SHADOW_CHROMA or a[0]>=b[0]:continue
        turn=np.degrees(np.arctan2(a[2],a[1])-np.arctan2(b[2],b[1]))
        if abs((turn+180)%360-180)<SHADOW_HUE:return True
    return False

def validate_samples(samples,rgb,alpha,rejected):
    accepted=[]
    for s in samples:
        conflict=next((o for o in samples if o is not s and o['kind']!=s['kind'] and plausible(o['kind'],o['meanRgb']) and same_hue(o['meanRgb'],s['meanRgb'])),None)
        if plausible(s['kind'],s['meanRgb']) or conflict is None:
            accepted.append(s);continue
        replacement=resample(s['kind'],rgb,alpha,[o['meanRgb'] for o in samples if o is not s])
        if replacement is None:
            rejected.append(dict(kind=s['kind'],reason='sample-colour-belongs-to-'+conflict['kind']));continue
        rejected.append(dict(kind=s['kind'],reason='resampled: sample-colour-belongs-to-'+conflict['kind']))
        accepted.append(replacement)
    return accepted

def prepare(job,profile,out,photo,status):
    """Run before shape inference, while its GPU models are not resident."""
    from quantized_photo import Analyzer,schema
    from reconstruction_recipe import atomic_json
    path=Path(out)/photo['file'];digest=hashlib.sha256(path.read_bytes()).hexdigest()
    if digest!=photo['sha256']:raise ValueError('素材の元写真が変更されています。')
    with Image.open(path) as original:image=ImageOps.exif_transpose(original).convert('RGB')
    from photo_preparation import cutout
    rgba=np.asarray(cutout(image,profile,photo.get('cutBox'))[0],np.float32)/255
    import segmentation;segmentation.release()
    sample_schema=schema(dict(materials=dict(type='array',minItems=1,maxItems=4,items=schema(dict(
        kind=dict(type='string',enum=list(KINDS)),
        sampleBox=dict(type='array',minItems=4,maxItems=4,items=dict(type='integer',minimum=0,maximum=1000)))))))
    status('写真から布・木・金属などの素材の領域を調べています')
    analysis_dir=Path(out)/'material-analysis';analysis_dir.mkdir(exist_ok=True)
    p=dict(profile,photoAnalysisParallel=1,photoAnalysisImageEdge=1024)
    prompt=('Identify distinct visible MATERIALS of this furniture. Return JSON. '
        'For each material give a SMALL clean interior sampleBox=[left,top,right,bottom] in 0..1000 of the FULL image. '
        'Do not select the whole object. Exclude background, furniture outline, seams, handles, hard shadow and reflections. '
        'Use leather for genuine or synthetic (PU/PVC) leather, fabric for woven or knitted textiles. '
        'For fabric or leather choose a flat patch within a cushion. For wood choose a patch within a board or leg. '
        'Only materials visibly present. These samples will synthesize repeatable materials, NOT a product photo projection.')
    rejected=[];samples=[];failures=[]
    # A second, lighter attempt (smaller image, default image tokens) survives transient GPU memory pressure from
    # the open app, which stalled the first request beyond its timeout (Coccole, PSF).
    from contextlib import nullcontext
    for attempt,(edge,tokens) in enumerate(MATERIAL_ATTEMPTS):
        # The photo questions' running model is asked first; a fresh one only if that fails.
        running=profile.get('_analyzer') if attempt==0 else None
        analyzer=running or Analyzer(dict(p,photoAnalysisImageEdge=edge),analysis_dir,image_tokens=tokens)
        try:
            with nullcontext() if running else analyzer:
                # Four materials with boxes need ~200 tokens; the 180 default truncated multi-material answers
                # and turned the whole product into a colour-only 'other' material.
                analysis=analyzer.ask([image],prompt,sample_schema,max_tokens=MATERIAL_ANSWER_TOKENS)
                execution=dict(analyzer.evidence,attempt=attempt+1,earlierFailures=failures)
            break
        except (TimeoutError,RuntimeError,ValueError,AssertionError) as error:
            failures.append(str(error)[:300])
            analysis=dict(materials=[]);execution=dict(analyzer.evidence,failure=str(error)[:500],earlierFailures=failures[:-1])
    if not analysis['materials'] and failures:
        rejected.append(dict(kind='other',reason='material-analysis-unconfirmed: '+failures[-1]))
    for row in analysis['materials']:
        try:
            original_rgb=np.asarray(image,np.float32)/255
            patch,box=interior_patch(original_rgb,rgba[:,:,3],row['sampleBox'],strict_roi=True)
            if any(s['kind']==row['kind'] for s in samples):continue
            samples.append(dict(kind=row['kind'],samplePixels=box,sampleSha256=hashlib.sha256(np.uint8(np.rint(patch*255)).tobytes()).hexdigest(),
                meanRgb=np.median(patch.reshape(-1,3),axis=0).tolist(),tileScaleMm=PARAMETERS[row['kind']][3],status='observed-interior-sample'))
        except ValueError as error:
            rejected.append(dict(kind=row['kind'],reason=str(error)))
            # A thin wooden rail may have no clean texture patch after edge exclusion.
            # Retain its observed material colour instead of turning it into upholstery.
            if any(s['kind']==row['kind'] for s in samples):continue
            box=row['sampleBox'];w,h=image.size
            x0,y0,x1,y1=[round(v*(w if i%2==0 else h)/1000) for i,v in enumerate(box)]
            values=(np.asarray(image,np.float32)/255)[y0:y1,x0:x1][rgba[y0:y1,x0:x1,3]>.98]
            if len(values)>=32:
                light=values@np.array([.2126,.7152,.0722]);values=values[(light>=np.quantile(light,.3))&(light<=np.quantile(light,.9))]
                samples.append(dict(kind=row['kind'],samplePixels=[],sampleSha256='',meanRgb=np.median(values,axis=0).tolist(),
                    tileScaleMm=PARAMETERS[row['kind']][3],status='colour-estimate-insufficient-sample'))
    samples=merge_same_colour(validate_samples(samples,np.asarray(image,np.float32)/255,rgba[:,:,3],rejected),rejected)
    if samples:samples=merge_same_colour(add_missing_families(samples,np.asarray(image,np.float32)/255,rgba[:,:,3],job,rejected),rejected)
    if not samples:
        # Without an answer, the product text names the material (オーク → wood) and the photo still shows its
        # texture: sample the largest colour family instead of returning a flat colour.
        kind=text_material(job)
        found=resample(kind or 'other',np.asarray(image,np.float32)/255,rgba[:,:,3],[]) if kind or failures else None
        if found is not None:
            found.update(resampled='largest-colour-family'+('-and-product-text' if kind else ''))
            samples=[found]
    if not samples:
        values=rgba[:,:,:3][rgba[:,:,3]>.98]
        if len(values)<256:raise ValueError('素材を推定する前景が不足しています。')
        samples=[dict(kind='other',samplePixels=[],sampleSha256='',meanRgb=np.median(values,axis=0).tolist(),tileScaleMm=180.,status='colour-estimate-insufficient-sample')]
    plan=dict(mode=MODE,sourceId=photo['id'],sourceSha256=digest,sourcePixels=list(image.size),samples=samples,rejected=rejected,
        estimated=['roughness','metallic','microsurface-normal','hidden-material-regions','physical-texture-scale'],analysis=execution)
    plan['analysis']['materialSamplingCodeHash']=hashlib.sha256(Path(__file__).read_bytes()).hexdigest()
    ys,xs=np.where(rgba[:,:,3]>.98)
    mm_per_pixel=float(job['source']['dimensions']['widthMm'])/max(1,int(xs.max()-xs.min()))
    for sample in samples:
        if sample['samplePixels']:
            box=sample['samplePixels'];sample['tileScaleMm']=float(np.clip(2*max(box[2]-box[0],box[3]-box[1])*mm_per_pixel,30,2000))
    atomic_json(Path(out)/'material-plan.json',plan)
    return plan

EXEMPLAR_MIN_TEXELS=2000
EXEMPLAR_EDGE_SIGMA=2.0     # px; above wood grain / weave scale, below panel edges and gaps
EXEMPLAR_EDGE_FACTOR=3.0    # an edge is this many times the material's median gradient
EXEMPLAR_SHADOW=.7          # darker than this share of the material's median lightness is shadow
# Long thin clean regions (an apron, a rail, a board edge) are valid sources: a single front photo of a table often
# shows its wood only there. A rectangle needs a short side of EXEMPLAR_MIN_SIDE px and EXEMPLAR_MIN_AREA px.
EXEMPLAR_MIN_SIDE=12
EXEMPLAR_MIN_AREA=48*48
EXEMPLAR_SEEDS=12
def largest_rectangle(mask,max_half):
    """Largest axis-aligned rectangle inside mask, grown from several well-separated interior seeds.
    Returns (x, y, half_width, half_height) or None."""
    distance=distance_transform_edt(np.pad(mask,1))[1:-1,1:-1];size_y,size_x=mask.shape
    work=distance.copy();best=None
    for _ in range(EXEMPLAR_SEEDS):
        y,x=np.unravel_index(np.argmax(work),work.shape);radius=work[y,x]
        if radius<EXEMPLAR_MIN_SIDE/2:break
        half=max(1,int(radius/np.sqrt(2))-1)
        work[max(0,y-3*int(radius)-1):y+3*int(radius)+2,max(0,x-3*int(radius)-1):x+3*int(radius)+2]=0
        for first in (0,1):          # grow the long side first, in either direction
            hx=hy=half
            for axis in (first,1-first):
                for extent in range((hx if axis==0 else hy)+1,max_half+1):
                    xx,yy=(extent,hy) if axis==0 else (hx,extent)
                    if x-xx<0 or y-yy<0 or x+xx>size_x or y+yy>size_y or not mask[y-yy:y+yy,x-xx:x+xx].all():break
                    hx,hy=xx,yy
            if 2*min(hx,hy)>=EXEMPLAR_MIN_SIDE and 4*hx*hy>=EXEMPLAR_MIN_AREA and (best is None or hx*hy>best[2]*best[3]):
                best=(int(x),int(y),hx,hy)
    return best

def straight_grain(patch):
    """Wood repeated over hidden faces: keep grain lines (averaged along the grain) and fine texture, drop isolated
    figure blobs, which repeat as regular mottling across a long top."""
    from scipy.ndimage import gaussian_filter1d
    lum=patch@np.array([.2126,.7152,.0722]);gy,gx=np.gradient(gaussian_filter(lum,1))
    across_cols,across_rows=float(np.sum(gx**2)),float(np.sum(gy**2))
    if max(across_cols,across_rows)<min(across_cols,across_rows)*GRAIN_ANISOTROPY:return patch
    along=0 if across_cols>across_rows else 1           # lines vary across columns -> they run along the rows axis
    lines=gaussian_filter1d(patch,max(4.,patch.shape[along]/STRAIGHT_GRAIN_DIVISOR),axis=along,mode='reflect')
    fine=patch-gaussian_filter(patch,(1.5,1.5,0))
    return np.clip(lines+STRAIGHT_GRAIN_FINE*fine,0,1)

STRAIGHT_GRAIN_DIVISOR=4
STRAIGHT_GRAIN_FINE=.6
BOARD_ASPECT=3.
BOARD_TONE=.04
def board_tile(strip):
    """ADR-040: a long thin wood sample (Coccole: the apron, the only flat wood its one photo shows) is a board. Quilting
    it into a square repeated its few rows as even stripes over the whole top. Stack copies as boards instead, each
    shifted along its length and slightly different in tone, as a board-built top is. Square tile, wraps both ways."""
    strip=np.asarray(strip,np.float32)
    if strip.shape[0]>strip.shape[1]:strip=strip.transpose(1,0,2)      # boards run along the tile rows
    h,length=strip.shape[:2]
    # Flatten the photo's lighting gradient along the strip; keep its grain and colour.
    strip=np.clip(strip-gaussian_filter(strip,(0,max(4,length/6),0))+np.median(strip.reshape(-1,3),axis=0),0,1)
    # Wrap the board end into its start over a short overlap, so each board repeats without a hard butt joint.
    overlap=max(2,length//8);ramp=np.linspace(0,1,overlap)[None,:,None]
    board=strip[:,:length-overlap].copy();board[:,:overlap]=strip[:,length-overlap:]*(1-ramp)+strip[:,:overlap]*ramp
    count=max(2,int(round(board.shape[1]/h)));rng=np.random.default_rng(7)
    rows=[np.roll(board,int(rng.integers(0,board.shape[1])),axis=1)*(1+rng.normal(0,BOARD_TONE)) for _ in range(count)]
    tile=np.concatenate(rows,axis=0)
    from PIL import Image as _I
    size=int(min(512,max(128,board.shape[1])))
    tile=np.stack([np.asarray(_I.fromarray(tile[:,:,k].astype(np.float32)).resize((size,size),_I.BILINEAR)) for k in range(3)],-1)
    return np.clip(tile,0,1).astype(np.float32),board.shape[1]   # tile, photo pixels it spans

EXEMPLAR_MAX_CONTRAST=.13;BASE_LEVELS=(.55,.75)
def photo_exemplar(region,positions,exemplar_views,base,ratio_median,max_half=192,kind=None):
    """Largest axis-aligned rectangle of this material in the photo that saw most of it, delit with the
    same detail ratio as the visible faces, quilted into a seamless tile. Returns (tile, tile size in mm)."""
    from scipy.ndimage import binary_closing
    from multiview_texture import photo_detail
    from photo_camera import project
    index=exemplar_views['view'][region]
    if len(index)<EXEMPLAR_MIN_TEXELS or (index<0).all():return None
    k=int(np.bincount(index[index>=0]).argmax());photo,camera=exemplar_views['views'][k]
    pick=region&(exemplar_views['view']==k);xy=exemplar_views['xy'][pick];size=photo.shape[0]
    mask=np.zeros(photo.shape[:2],bool);px=np.clip(np.rint(xy).astype(int),0,size-1);mask[px[:,1],px[:,0]]=True
    mask=binary_closing(mask,iterations=2)&(photo[:,:,3]>.8)
    # The tile repeats over every hidden face, so it must hold the material only: no photographed panel edges,
    # drawer gaps or shelf fronts (repeated as regular dashes, a cardboard look) and no deep cabinet shadow.
    from scipy.ndimage import gaussian_gradient_magnitude,binary_dilation
    lum=photo[:,:,:3]@np.array([.2126,.7152,.0722],np.float32)
    if mask.sum()>=EXEMPLAR_MIN_TEXELS:
        gradient=gaussian_gradient_magnitude(lum,EXEMPLAR_EDGE_SIGMA)
        edges=binary_dilation(gradient>max(.01,EXEMPLAR_EDGE_FACTOR*float(np.median(gradient[mask]))),iterations=2)
        shade=gaussian_filter(lum,8);shadow=shade<EXEMPLAR_SHADOW*float(np.median(shade[mask]))
        mask&=~edges&~shadow
    found=largest_rectangle(mask,max_half)
    if found is None:return None
    x,y,hx,hy=found
    ratio=photo_detail(photo)[y-hy:y+hy,x-hx:x+hx]/ratio_median
    # Slats and reeded fronts are shape, not material (DEMI's top was covered with its doors' grooves).
    if kind=='wood' and float(np.std(np.log(np.maximum(ratio@np.array([.2126,.7152,.0722]),.05))))>EXEMPLAR_MAX_CONTRAST:return None
    patch=np.clip(base*ratio,0,1)[::-1]            # rows upward, like the object-space mapping (z / y up)
    _,depth=project(positions[pick],camera)
    mm_per_pixel=float(np.median(depth))/camera['focal']
    if kind=='wood' and max(patch.shape[:2])>=BOARD_ASPECT*min(patch.shape[:2]):
        tile,span=board_tile(patch)
        tile=np.clip(tile*(base/np.maximum(np.mean(tile.reshape(-1,3),axis=0),1e-3)),0,1)
        return tile,span*mm_per_pixel
    if kind=='wood':patch=straight_grain(patch)
    tile=seamless_tile(patch,size=int(min(512,max(128,2*min(patch.shape[:2])))))
    tile=np.clip(tile*(base/np.maximum(np.mean(tile.reshape(-1,3),axis=0),1e-3)),0,1)
    return tile,len(tile)*mm_per_pixel

# A per-channel detail ratio on a saturated base clips one channel and turns edge highlights yellow (ADR-039).
def fit_gamut(rgb):
    """Photo detail is applied per channel as before; only where a channel would clip (a bright edge on a saturated
    base) the colour is scaled down as a whole, so the highlight keeps its hue instead of turning yellow."""
    peak=np.max(rgb,axis=-1,keepdims=True)
    return np.clip(np.where(peak>1,rgb/np.maximum(peak,1e-6),rgb),0,1)

SHALLOW_MAX_LIFT=.12
SHALLOW_MAX_WEIGHT=.7
EXTEND_REACH=.08       # share of the object's size over which photographed detail continues past a photo's edge
EXTEND_NORMAL_DOT=.95   # same flat surface: the photographed texel faces the same way
THROUGH_REACH=.10       # thin boards: share of the object's size within which an opposite face is the same board
THROUGH_NORMAL_DOT=-.9
THROUGH_CLEAN=(.7,1.4)   # photographed lightness vs the material's median: darker is shadow, brighter is hardware/glare
def clean_photo(low,seen):
    lum=low@np.array([.2126,.7152,.0722],np.float32)
    if not seen.any():return np.zeros(len(low),bool)
    median=float(np.median(lum[seen]))
    return seen&(lum>=THROUGH_CLEAN[0]*median)&(lum<=THROUGH_CLEAN[1]*median)
THROUGH_EDGE_MM=30.     # sources this close to a turned surface are left out
THROUGH_DETAIL_MM=25.   # detail finer than this crosses to the opposite face (grain, board joints)
def fine_photo_detail(detail,valid,positions):
    """Photo detail with variation wider than THROUGH_DETAIL_MM divided out, in atlas space."""
    step=np.linalg.norm(np.diff(positions,axis=1),axis=2);ok=valid[:,1:]&valid[:,:-1]
    texel=float(np.median(step[ok])) if ok.any() else 1.
    sigma=max(1.,THROUGH_DETAIL_MM/max(texel,1e-6));inside=valid.astype(np.float32)
    weight=np.maximum(gaussian_filter(inside,sigma),1e-3)
    broad=np.stack([gaussian_filter(detail[:,:,k]*inside,sigma)/weight for k in range(3)],-1)
    return np.where(valid[:,:,None],detail/np.maximum(broad,1e-3),1.).astype(np.float32)
THROUGH_OTHER_SHARE=0.  # the sharp opposite face wins over an other-angle photo's slanted view (Porto panel)
def through_detail(points,normals,parts,w,d,trusted=None,source_detail=None,clean=None,view=None):
    """ADR-040: an unphotographed face of a thin board (a side panel's outer face, a top's underside) shows the planks
    of its photographed opposite face: solid wood and veneered boards run their boards through to both faces.
    Copy the detail straight across the board's thickness, mirrored as the board is. Sources are the shape-input photos
    (`trusted`); a face only an other-angle photo saw (blurred at that angle) keeps THROUGH_OTHER_SHARE of its own."""
    from scipy.spatial import cKDTree
    trusted=np.ones(len(w),bool) if trusted is None else trusted
    sharp=(w[:,0]>.5)&trusted;target=np.flatnonzero(~sharp)
    # Sources exclude shadow and bright hardware (`clean`): they are lighting and fittings, not the board.
    source=np.flatnonzero(sharp&(True if clean is None else clean))
    # Near an edge where the surface turns (a panel meeting the top), a photo's pixels of the neighbouring face land
    # on this one within the registration error; those are not this board's grain.
    if len(source):
        probe=np.arange(0,len(points),max(1,len(points)//30000));near=cKDTree(points[probe])   # coarse: 12 neighbours span ~the edge distance
        _,nb=near.query(points[source],k=12,distance_upper_bound=THROUGH_EDGE_MM,workers=-1)
        ok=nb<len(probe);nb=np.where(ok,nb,0)
        turned=np.any(ok&(np.abs(np.einsum('ij,ikj->ik',normals[source],normals[probe[nb]]))<.5),axis=1)   # perpendicular, not the opposite face
        source=source[~turned]
    if len(source)<256 or not len(target):return w,d
    reach=float(np.max(np.ptp(points,axis=0)))*THROUGH_REACH
    def match(source,target):
        src=source[::max(1,len(source)//300000)];tree=cKDTree(points[src])
        dist,j=tree.query(points[target],k=8,distance_upper_bound=reach,eps=.5,workers=-1)
        found=np.isfinite(dist);j=np.where(found,j,0);q=src[j]
        opposite=found&(np.einsum('ij,ikj->ik',normals[target],normals[q])<THROUGH_NORMAL_DOT)&(parts[target][:,None]==parts[q])
        # Straight across: the step to the opposite face runs along this face's normal.
        step=points[q]-points[target][:,None,:];along=-np.einsum('ikj,ij->ik',step,normals[target])
        across=np.linalg.norm(step+along[:,:,None]*normals[target][:,None,:],axis=2)
        opposite&=(along>0)&(across<np.maximum(along*.5,reach*.05))
        has=opposite.any(axis=1);first=np.argmax(opposite,axis=1)
        return target[has],q[has,first[has]]
    # Prefer the photo that saw most of the source face: a face seen partly by two photos (Porto's panel, partly
    # hidden by the leg in the side view) differs in tone between them. The other photo fills only what it alone saw.
    preferred=np.ones(len(source),bool)
    if view is not None:
        axis=np.argmax(np.abs(normals[source]),axis=1);sign=normals[source][np.arange(len(source)),axis]>0
        group=axis*2+sign
        for g in np.unique(group):
            members=group==g;views=view[source][members]
            if (views>=0).any():preferred[members]=views==np.bincount(views[views>=0]).argmax()
    t,m=match(source[preferred],target) if preferred.sum()>=256 else (np.zeros(0,np.int64),np.zeros(0,np.int64))
    rest=np.setdiff1d(target,t)
    if len(rest) and (~preferred).any():
        t2,m2=match(source,rest);t=np.concatenate([t,t2]);m=np.concatenate([m,m2])
    own=w[t]*np.where(trusted[t],1.,THROUGH_OTHER_SHARE)[:,None]
    # Fine detail only (source_detail): the photographed face also holds lighting and hardware (Porto: the top's
    # shadow and a white bracket on the panel's inner face), which do not belong on the opposite face.
    src_d=d if source_detail is None else source_detail
    w=w.copy();d=d.copy();d[t]=d[t]*own+src_d[m]*(1-own);w[t,0]=1.
    return w,d

def continue_detail(points,normals,parts,w,d):
    """ADR-040: continue photographed detail a short way onto the unphotographed rest of the same surface by mirroring
    it across the photo's edge. Where one photo's view of a tabletop ends, grain lines then run on instead of
    switching to a differently phased synthetic pattern (a visible step). Returns (weight, detail) to use."""
    from scipy.spatial import cKDTree
    source=w[:,0]>.5;target=~source
    if source.sum()<256 or not target.any():return w,d
    reach=float(np.max(np.ptp(points,axis=0)))*EXTEND_REACH
    src=np.flatnonzero(source)[::max(1,int(source.sum())//300000)];tree=cKDTree(points[src])
    # Only texels in or next to a reach-sized cell holding photographed texels can be within reach.
    origin=points.min(0)-reach;key=lambda c:(c[:,0]*4096+c[:,1])*4096+c[:,2]
    cell=lambda p:np.floor((p-origin)/reach).astype(np.int64)
    occupied=np.unique(cell(points[src]),axis=0)
    near=np.unique(np.concatenate([key(occupied+o) for o in np.array(np.meshgrid(*[[-1,0,1]]*3)).reshape(3,-1).T]))
    t=np.flatnonzero(target);t=t[np.isin(key(cell(points[t])),near)]
    if not len(t):return w,d
    dist,j=tree.query(points[t],distance_upper_bound=reach,eps=.5,workers=-1)
    ok=np.isfinite(dist);t,dist,j=t[ok],dist[ok],j[ok]
    same=lambda a,b:(np.sum(normals[a]*normals[b],axis=1)>EXTEND_NORMAL_DOT)&(parts[a]==parts[b])
    q=src[j];keep=same(t,q);t,dist,q=t[keep],dist[keep],q[keep]
    _,m=tree.query(2*points[q]-points[t],workers=-1);m=src[m]
    m=np.where(same(t,m),m,q)
    weight=np.clip(1-dist/reach,0,1)
    use=weight>w[t,0];t,weight,m=t[use],weight[use],m[use]
    # A texel this photo saw at an angle keeps its own share of photographed detail; continuation adds the rest.
    own=w[t];w=w.copy();d=d.copy();d[t]=(d[t]*own+d[m]*(weight[:,None]-own))/weight[:,None];w[t,0]=weight
    return w,d
# Fine grain/weave only. ADR-041: raising the coarse band (3-24 texels) enlarged the sample tile's own patches and
# repeats (SALA's top became short planks, greeniche showed square repeats) without improving the photo match.
CONTRAST_BANDS=((0.,3.),)
CONTRAST_MAX_GAIN=3.
CONTRAST_CORE_PX=24.   # measure away from the material border (its blur mixes in outside values)
CONTRAST_KINDS=('wood',)
TRANSFER_KINDS=('wood',)
CONTRAST_MIN_TEXELS=20000
def match_photo_contrast(colors,area,photographed,unseen,weight):
    """ADR-040: faces no shape-input photo saw were filled with a quilted, straightened, delit sample and showed
    about half the grain and board variation of the photographed faces of the same material (a plastic look).
    Raise their lightness variation, per scale band, to what the photographed faces of this material show.
    Colour and mean lightness are kept; only the contrast of the existing pattern changes."""
    # Only faces no photo saw: other-angle photo detail is real but carries registration marks a boost would enlarge.
    reference=area&photographed;target=area&unseen
    if reference.sum()<CONTRAST_MIN_TEXELS or target.sum()<CONTRAST_MIN_TEXELS:return None
    lum=np.log(np.maximum(colors@np.array([.2126,.7152,.0722],np.float32),1e-3))
    inside=area.astype(np.float32)
    def blur(sigma):
        if sigma<=0:return lum
        return gaussian_filter(lum*inside,sigma)/np.maximum(gaussian_filter(inside,sigma),1e-3)
    levels=[blur(s) for s in sorted({s for band in CONTRAST_BANDS for s in band})];at={s:l for s,l in zip(sorted({s for band in CONTRAST_BANDS for s in band}),levels)}
    # Texels near the material's border mix in outside values; measure away from it.
    core=distance_transform_edt(area)>CONTRAST_CORE_PX
    # Robust spread: photographed panel edges and gaps are rare, strong values and must not set the target.
    spread=lambda x:float(np.median(np.abs(x-np.median(x))))*1.4826
    delta=np.zeros(lum.shape,np.float32);gains=[]
    for low,high in CONTRAST_BANDS:
        band=at[low]-at[high]
        ref=band[reference&core];tgt=band[target&core]
        if len(ref)<CONTRAST_MIN_TEXELS//4 or len(tgt)<CONTRAST_MIN_TEXELS//4:gains.append(1.);continue
        gain=float(np.clip(spread(ref)/max(spread(tgt),1e-4),1.,CONTRAST_MAX_GAIN));gains.append(round(gain,2))
        delta+=(gain-1)*band
    # Partly photographed texels (low weight) take the remaining share.
    share=np.clip(1-weight,0,1)*target
    colors[area]=fit_gamut(colors[area]*np.exp(delta*share)[area][:,None])
    return dict(gains=gains,referenceTexels=int(reference.sum()),targetTexels=int(target.sum()))

SHALLOW_MAX_COVERED=.3
def shallow_needed(normals,parts,photographed):
    """Per surface (part x facing direction): True where photographed texels cover under SHALLOW_MAX_COVERED of it."""
    axis=np.argmax(np.abs(normals),axis=1);sign=np.sign(normals[np.arange(len(normals)),axis]).astype(np.int64)
    group=(axis*2+(sign>0))+(0 if parts is None else (np.asarray(parts,np.int64)+1)*8)
    _,inverse=np.unique(group,return_inverse=True)
    share=np.bincount(inverse,photographed.astype(np.float64))/np.maximum(np.bincount(inverse),1)
    return share[inverse]<SHALLOW_MAX_COVERED
MINORITY_MARGIN=2.        # ADR-041: the minority must be this many times nearer than the photographed majority
MINORITY_REACH=.05        # ADR-041: share of the object's size: the far side of a leg is within this
SHALLOW_KINDS=('wood',)   # planar boards: shallow-view streaks run along the board like its grain
FINE_TILE=3.;FINE_SHARE=.5
PLAIN_KINDS=('plastic','other','glass');PLAIN_MAX=1.03
GAIN_RANGE=(.75,1.35)
def guided_materials(guide,samples):
    """The generator's materials, each with the photographed colour and, where one matches, the photo's own sample."""
    import surface_colour as SC
    found,observed=guide['materials'],guide['observed'];kinds=SC.kinds(found,observed,samples)
    guide['labels'],keep,index=SC.merge_shades(guide['labels'],found,observed,kinds,samples);found,observed,kinds=[[x[i] for i in keep] for x in (found,observed,kinds)]
    # The merged material's colour comes from its whole photographed area, not from the shade alone.
    if len(keep)<len(index) and guide.get('shown') is not None:
        photo,best=guide['shown'];observed=SC.observed(photo,index[best],photo[:,:,3]>.8,len(keep))
    guide.update(materials=found,observed=observed)
    light=np.array([.2126,.7152,.0722])
    gains=[float(np.clip((o@light)/max(float(np.asarray(f['rgb'])@light),.02),*GAIN_RANGE)) for f,o in zip(found,observed) if o is not None and float(np.asarray(f['rgb'])@light)>.08]
    gain=float(np.median(gains)) if gains else 1.;rows=[];taken=set()
    for f,o,(kind,j) in zip(found,observed,kinds):
        rgb=np.asarray(o) if o is not None else np.clip(np.asarray(f['rgb'])*gain,0,1)
        sample=samples[j] if j is not None and j not in taken and samples[j]['samplePixels'] else None
        if sample is not None:taken.add(j)
        rows.append(dict(kind=kind,samplePixels=sample['samplePixels'] if sample else [],sampleSha256=sample['sampleSha256'] if sample else '',meanRgb=[float(x) for x in rgb],
            tileScaleMm=sample['tileScaleMm'] if sample else PARAMETERS[kind][3],status=sample['status'] if sample else 'colour-estimate-insufficient-sample',roughness=f['roughness']))
    return rows

def generate_atlas(positions,normals,valid,observed,seen,plan,out,photos,detail=None,detail_weight=None,observed_low=None,exemplar_views=None,surface_parts=None,colour_override=None,shallow=None,near_occlusion=None,seen_facing=None,guide=None,direct_projection=None):
    """Transfer MATERIAL IDs from observations; sample synthesized tiles in object space."""
    from scipy.spatial import cKDTree
    from scipy.ndimage import map_coordinates
    source=next(p for p in photos if p['id']==plan['sourceId'])
    path=Path(out)/source['file']
    if hashlib.sha256(path.read_bytes()).hexdigest()!=plan['sourceSha256']:raise ValueError('素材サンプルの出典ハッシュが一致しません。')
    with Image.open(path) as image:rgb=np.asarray(ImageOps.exif_transpose(image).convert('RGB'),np.float32)/255
    materials=plan['samples'] if guide is None else guided_materials(guide,plan['samples']);means=np.array([s['meanRgb'] for s in materials])
    assignments=np.zeros(valid.shape,np.int32)
    # Chromaticity and a small luminance term prevent shadow alone changing material identity.
    def features(a):
        l=np.maximum(np.mean(a,axis=-1,keepdims=True),.03)
        return np.concatenate((a/l,np.log(l)*.15),axis=-1)
    region_evidence=[];part_report=None
    if guide is not None:
        assignments[valid]=guide['labels'][valid]
        import surface_colour as SC
        size=float(np.max(np.ptp(positions[valid],axis=0)));assignments[valid],strays=SC.one_per_surface(assignments[valid],positions[valid],normals[valid],seen[valid],size,[i for i,m in enumerate(materials) if m['kind'] in ('fabric','leather')])
        part_report={'strayTexelsSettled':strays}
    elif seen.any():
        distances=np.sum((features(observed[seen])[:,None,:]-features(means)[None,:,:])**2,axis=2)
        # Metal/glass is a strong optical claim (mirror-like). When the colour evidence cannot tell such a
        # sample from another one (USM: white panel, frame and glass all sampled at 0.95), it must not win ties.
        distances+=np.array([AMBIGUOUS_OPTICAL_PENALTY if s['kind'] in ('metal','glass') else 0. for s in materials])[None,:]
        labels=np.argmin(distances,axis=1)
        confident=np.min(distances,axis=1)<.12
        dominant=int(np.argmax(np.bincount(labels[confident],minlength=len(materials)))) if confident.any() else 0
        labels[~confident]=dominant
        labels=settle_doubtful(labels,distances,positions[seen],features(means))
        assignments[seen]=labels
        votes=np.zeros(valid.shape,bool);votes[seen]=confident
        if np.any(valid&~seen):
            # A 2048 atlas has millions of near-duplicate texel positions; an evenly thinned reference set
            # (at most 200k points, still dense on every face) keeps the nearest-region transfer fast.
            reference=np.flatnonzero(np.ones(len(labels),bool))[::max(1,len(labels)//200000)]
            tree=cKDTree(positions[seen][reference]);distance,nearest=tree.query(positions[valid&~seen],workers=-1)
            transferred=labels[reference][nearest]
            # ADR-041: a minority material continues onto unseen faces only close to where it was seen (the far side of a
            # leg). Beyond that the majority material holds: the nearest-texel rule spread nora's glass door over the top
            # and sides of its wooden case, and a same-facing exception still carried the counter's grey sides across
            # the side panels.
            majority=int(np.argmax(np.bincount(labels,minlength=len(materials))))
            far=distance>MINORITY_REACH*float(np.max(np.ptp(positions[valid],axis=0)))
            # ... and only where it is clearly nearer than the photographed majority (nora: a band beside the door and
            # counter stayed grey although the side panel's own photographed wood edge was as close).
            minority=np.flatnonzero((transferred!=majority)&~far)
            if len(minority):
                major=reference[labels[reference]==majority]
                if len(major):
                    to_major,_=cKDTree(positions[seen][major]).query(positions[valid&~seen][minority],workers=-1)
                    far[minority[distance[minority]*MINORITY_MARGIN>to_major]]=True
            transferred[(transferred!=majority)&far]=majority
            assignments[valid&~seen]=transferred
            # Euclidean nearest colour alone spreads a thin wood frame onto a
            # deep upholstered seat. Keep a minority material localized when
            # every observation confines it to a narrow height band.
            dominant=int(np.argmax(np.bincount(labels,minlength=len(materials))))
            total_height=max(float(np.ptp(positions[valid,2])),1.)
            for i in range(len(materials)):
                evidence=positions[seen][labels==i]
                if len(evidence)<32 or len(evidence)>=len(labels)*.35:continue
                low,high=np.quantile(evidence[:,2],[.05,.95])
                median=float(np.median(evidence[:,2]));mad=float(np.median(np.abs(evidence[:,2]-median)))
                region_evidence.append(dict(kind=materials[i]['kind'],observedZ=[float(low),float(high)],medianZ=median,madZ=mad,totalHeight=total_height))
                if high-low<total_height*.5:
                    outside=(positions[:,:,2]<low-total_height*.04)|(positions[:,:,2]>high+total_height*.04)
                    assignments[valid&~seen&outside&(assignments==i)]=dominant
            hidden=valid&~votes
            assignments[hidden]=same_surface(assignments[hidden],positions[hidden],normals[hidden],positions[votes],normals[votes],assignments[votes],float(np.max(np.ptp(positions[valid],axis=0))),len(materials))
        if surface_parts is not None:
            from surface_parts import regularize,transfer_within_parts
            moved=transfer_within_parts(assignments,votes&valid,valid,positions,surface_parts['map'],surface_parts['fraction'])
            part_report=dict(surface_parts['report'],withinPartTransferTexels=moved,**regularize(assignments,votes&valid,surface_parts['map'],surface_parts['fraction'],len(materials)))
    else:
        # No camera registration: record a dominant material estimate; do not invent spatial correspondence.
        # Minority material regions remain explicitly unresolved.
        assignments[valid]=0
    colors=np.zeros((*valid.shape,3),np.float32);height=np.zeros(valid.shape,np.float32)
    roughness=np.full(valid.shape,.65,np.float32);metallic=np.zeros(valid.shape,np.float32);sheen=np.zeros(valid.shape,np.float32)
    effective=np.zeros(valid.shape,np.float32)   # photo detail weight after continuation
    fine_detail=fine_photo_detail(detail,valid,positions) if detail is not None and guide is None else None
    counts=[];tiles=[];missed_texels=0;conflict_texels=0;exemplar_reports=[];grain_turns=[]
    from multiview_photos import srgb_to_lab
    from surface_colour import lit_levels
    def photographed_base(i):
        visible=observed[valid&(assignments==i)&seen&(detail_weight>.5)] if detail is not None else []
        return np.median(visible,axis=0) if len(visible)>=256 else np.asarray(materials[i]['meanRgb'],np.float32)
    reference_labs=srgb_to_lab(np.clip(np.array([photographed_base(i) for i in range(len(materials))]),0,1))
    def far_from(local,reference):
        # A different material differs in hue/chroma or is much darker (black legs). A lighter patch of the same
        # hue is wear or a highlight on the same material (leather), never a new material.
        hue=np.linalg.norm(local[:,1:]-reference[None,1:],axis=1);darker=reference[0]-local[:,0]
        # A dark texel that keeps the material's own hue is its shaded side (LUNAM's arm), not another material.
        chroma=np.hypot(local[:,1],local[:,2]);own=np.hypot(reference[1],reference[2])
        turn=np.degrees(np.arctan2(local[:,2],local[:,1])-np.arctan2(reference[2],reference[1]));same=(chroma>=SHADOW_CHROMA*.6)&(own>=SHADOW_CHROMA)&(np.abs((turn+180)%360-180)<SHADOW_HUE)
        return ((hue>MISSED_MATERIAL_DELTA_E*.8)&~(same&(darker>0)))|((darker>MISSED_MATERIAL_DELTA_E)&~same)
    for i,sample in enumerate(materials):
        area=valid&(assignments==i);kind=sample['kind'];rough,metal,bump,scale=PARAMETERS[kind]
        if guide is not None:rough=float(np.clip((rough+sample['roughness'])/2,.1,.95))
        if not area.any():continue
        if sample['samplePixels']:
            x0,y0,x1,y1=sample['samplePixels'];patch=rgb[y0:y1,x0:x1]
            digest=hashlib.sha256(np.uint8(np.rint(patch*255)).tobytes()).hexdigest()
            if digest!=sample['sampleSha256']:raise ValueError('素材サンプルの内容が変更されています。')
            tile=seamless_tile(straight_grain(patch) if kind=='wood' else patch)
        else:tile=np.broadcast_to(np.asarray(sample['meanRgb'],np.float32),(256,256,3)).copy()
        tile_scale=max(float(sample['tileScaleMm']),1)
        exemplar=None
        if detail is not None:
            # Base colour of this material as photographed (median of its visible texels); the small
            # sample tile is biased toward its brighter interior and is only a fallback.
            # Base colour and detail normalization come from the shape-input / studio photos only (ADR-039):
            # other-angle photos differ in exposure.
            trusted=area&seen&(detail_weight>.5)&(colour_override if colour_override is not None else True)
            visible=observed[trusted]
            # (Tested in ADR-039: adding the shallow, top-lit colour to the base made the photo match worse on every
            # camera; a top's extra brightness is lighting, which the app adds again.)
            # Shade darkens more texels than highlights brighten: the colour itself is a little above the middle.
            if len(visible)>=256:
                level=visible@np.array([.2126,.7152,.0722]);low,high=np.quantile(level,lit_levels(level,BASE_LEVELS) if guide is not None else BASE_LEVELS);base=np.median(visible[(level>=low)&(level<=high)],axis=0)
            else:base=np.mean(tile.reshape(-1,3),axis=0)
            # The lighting blur also averages neighbouring materials (dark legs beside fabric), biasing
            # this material's ratio; renormalize so its visible ratio has median 1 per channel.
            ratios=detail[trusted]
            ratio_median=np.maximum(np.median(ratios,axis=0),.2) if len(ratios)>=256 else np.ones(3)
            # Unseen faces (ADR-034): repeat the largest photographed region of this material, delit and at
            # its measured scale, instead of the small sample; at least shift the sample to the base colour.
            exemplar=photo_exemplar(trusted,positions,exemplar_views,base,ratio_median,kind=kind) if exemplar_views else None
            if exemplar is not None:
                tile,tile_scale=exemplar;exemplar_reports.append(dict(kind=kind,scaleMm=round(tile_scale,1),pixels=list(tile.shape[:2])))
            else:tile=np.clip(tile*(base/np.maximum(np.mean(tile.reshape(-1,3),axis=0),1e-3)),0,1)
        tiles.append(tile)
        points=positions[area];ns=normals[area];axes=np.argmax(np.abs(ns),axis=1)
        # Object-space coordinates give every face a real material pattern, including unseen faces.
        uv=np.zeros((len(points),2))
        for axis,pair in [(0,(1,2)),(1,(0,2)),(2,(0,1))]:uv[axes==axis]=points[axes==axis][:,pair]
        if kind=='wood' and np.any(axes==2):
            # Tops and shelves run their grain along the object's length. The tile is often cut from an upright
            # face (vertical grain); turn it on horizontal faces when its grain would run front-to-back.
            gy,gx=np.gradient(gaussian_filter(tile@np.array([.2126,.7152,.0722]),1))
            across_cols,across_rows=float(np.sum(gx**2)),float(np.sum(gy**2))
            span=np.ptp(positions[valid][:,:2],axis=0);along_x=span[0]>=span[1]
            grain_rows=across_cols>across_rows*GRAIN_ANISOTROPY;grain_cols=across_rows>across_cols*GRAIN_ANISOTROPY
            if (grain_rows and along_x) or (grain_cols and not along_x):
                uv[axes==2]=points[axes==2][:,(1,0)];grain_turns.append(kind)
        coords=(uv/tile_scale*np.array([tile.shape[1]-1,tile.shape[0]-1])).T[::-1]
        c=np.stack([map_coordinates(tile[:,:,k],coords,order=1,mode='grid-wrap') for k in range(3)],axis=1)
        if guide is not None and kind=='wood' and detail is not None:
            # Unseen wood: the generator's own boards, grain and knots, with the fine pores of the photographed wood.
            fine=tile@np.array([.2126,.7152,.0722]);fine=fine/np.maximum(gaussian_filter(fine,FINE_TILE,mode='wrap'),.02)
            fine=map_coordinates(fine,coords,order=1,mode='grid-wrap')
            c=fit_gamut(np.asarray(base)[None]*guide['grain'][area]*(1+FINE_SHARE*(fine-1))[:,None])
        if direct_projection is not None and kind in ('wood','fabric','leather') and (sample['samplePixels'] or exemplar is not None):
            from surface_detail import sample_nonperiodic
            unseen=~direct_projection[area]
            if unseen.any():
                texture=sample_nonperiodic(tile,uv[unseen],tile_scale)
                colour=np.maximum(np.mean(tile,axis=(0,1)),.04)
                c[unseen]=np.clip(c[unseen]*(.55+.45*texture/colour),0,1)
        h=(c@np.array([.2126,.7152,.0722])-float(np.mean(c@np.array([.2126,.7152,.0722]) if guide is not None and len(c) else tile)))*bump
        if detail is not None:
            # Visible faces: the photographed grain, creases and seams on the material's own colour.
            # The ratio is lighting-normalized, so it adds no baked illumination or background.
            w=detail_weight[area][:,None].copy();d=detail[area]/ratio_median;c_tile=c
            # A plain surface has no pale pattern of its own: a brightening toward its border is the photo's light.
            if guide is not None and kind in PLAIN_KINDS:d=np.minimum(d,PLAIN_MAX)
            # Wood only: on fabric and leather the mirrored or copied detail is mostly the light and shade of folds
            # (TRON: pale smears on the seat).
            # With the generator's colours these are not needed, and they dragged shade and fittings onto tops and fronts
            # (SALA, MERAKI, Porto).
            if guide is None and surface_parts is not None and kind in TRANSFER_KINDS:
                w,d=through_detail(positions[area],normals[area],surface_parts['map'][area],w,d,colour_override[area] if colour_override is not None else None,fine_detail[area] if fine_detail is not None else None,(clean_photo(observed_low[area],seen[area]) if observed_low is not None else np.ones(int(area.sum()),bool))&(~near_occlusion[area] if near_occlusion is not None else True),exemplar_views['view'][area] if exemplar_views else None)
                w,d=continue_detail(positions[area],normals[area],surface_parts['map'][area],w,d)
            effective[area]=w[:,0]
            c=c*(1-w)+fit_gamut(base*d)*w
            if guide is None and shallow is not None and kind in SHALLOW_KINDS:
                # Lightness only: boards, knots and streaks along the surface, over the synthesized fine grain.
                # Capped: real board/knot detail is subtle (about +-10%); stronger values are stretched edge highlights.
                g=(np.minimum(shallow['weight'][area],SHALLOW_MAX_WEIGHT)*(1-w[:,0]))[:,None]
                # ADR-040: only where photos barely cover the surface (Coccole's top, seen at 9 degrees only). Where a photo
                # covers most of it (Porto's top), the shallow view's streaks formed a visible band beside the real grain.
                g[~shallow_needed(normals[area],surface_parts['map'][area] if surface_parts is not None else None,w[:,0]>.5)]=0
                lift=1+np.clip(shallow['lightness'][area]-1,-SHALLOW_MAX_LIFT,SHALLOW_MAX_LIFT)[:,None]
                c=np.clip(c*(1-g+g*lift),0,1)
            if observed_low is not None:
                confident=(seen[area])&(w[:,0]>.5)
                local=srgb_to_lab(np.clip(observed_low[area],0,1))
                far=far_from(local,srgb_to_lab(np.clip(base[None,:],0,1))[0])
                elsewhere=np.ones(len(local),bool)
                for j in range(len(materials)):
                    if j!=i:elsewhere&=far_from(local,reference_labs[j])
                # Material identification can miss a part (black metal legs read as low-chroma fabric): where the
                # photographed colour matches NO identified material, the photo wins. Where it matches ANOTHER
                # identified material, this texel saw that material through a small registration error (seat
                # colour on a thin leg); neither its colour nor its photo detail belongs here.
                missed=confident&far&elsewhere&(guide is None);conflict=confident&far&~elsewhere
                # Other-angle photos differ in exposure and white balance: their raw colour never overrides.
                if colour_override is not None:missed&=colour_override[area]
                c[missed]=np.clip(observed[area][missed],0,1);missed_texels+=int(missed.sum())
                c[conflict]=c_tile[conflict];w[conflict]=0;d[conflict]=1;conflict_texels+=int(conflict.sum())
            h=h*(1-w[:,0])+np.log(np.maximum(d@np.array([.2126,.7152,.0722]),1e-3))*PHOTO_RELIEF[kind]*w[:,0]
        r=np.full(len(c),rough,np.float32)
        if detail is not None and kind in GLOSS_FROM_LIGHTNESS:
            r=np.clip(rough-GLOSS_FROM_LIGHTNESS[kind]*(d@np.array([.2126,.7152,.0722])-1)*w[:,0],.15,.95)
        colors[area]=c;roughness[area]=r;metallic[area]=metal;sheen[area]=SHEEN.get(kind,0.);height[area]=h
        counts.append(dict(kind=kind,texels=int(area.sum()),observedTexels=int(np.sum(area&seen)),sampleStatus=sample['status']))
    if detail is not None and colour_override is not None:
        match_reports=[]
        for i,sample in enumerate(materials):
            # Wood only: its photographed variation is the grain itself. On fabric, leather and plastic it is mostly
            # light and shade of folds and creases; boosting that blotched TRON's seat (x2.6) and USM's panels (x3).
            if sample['kind'] not in CONTRAST_KINDS:continue
            report=match_photo_contrast(colors,valid&(assignments==i),seen&colour_override&(detail_weight>.8),~seen,effective)
            if report:match_reports.append(dict(kind=sample['kind'],**report))
    else:match_reports=None
    # Reconstruct small texture-space normal variations; never bake macro furniture normals into the normal map.
    dy,dx=np.gradient(height);normal=np.stack((-dx,dy,np.ones_like(dx)),axis=-1)
    normal/=np.maximum(np.linalg.norm(normal,axis=2,keepdims=True),1e-8)
    edge=distance_transform_edt(valid)<2;normal[edge]=[0,0,1]
    surface=np.stack([metallic,sheen,np.zeros_like(metallic)],-1)
    for name,data in [('base-color',colors),('normal',normal*.5+.5),('roughness',roughness),('metallic',surface)]:
        nearest=distance_transform_edt(~valid,return_distances=False,return_indices=True)
        data[~valid]=data[nearest[0][~valid],nearest[1][~valid]]
        Image.fromarray(np.uint8(np.rint(np.clip(data[::-1],0,1)*255))).save(Path(out)/(name+'.png'))
    from reconstruction_recipe import atomic_json
    atomic_json(Path(out)/'material-region-diagnostics.json',dict(regionEvidence=region_evidence,tileSynthesis='overlap-quilting-minimum-cut',photoExemplars=exemplar_reports,photographedColourOverrideTexels=missed_texels,otherMaterialPhotoTexels=conflict_texels,surfaceParts=part_report,horizontalGrainTurned=grain_turns,contrastMatch=match_reports,generatedMaterials=guide and [dict(g,kind=s['kind'],meanRgb=[float(x) for x in s['meanRgb']],sampled=bool(s['samplePixels'])) for g,s in zip(guide['materials'],materials)]))
    return dict(mode=MODE,plan=plan,regions=counts,photoRgbProjected=False,
        materialAssignment='generated-colour-and-photo-materials' if guide is not None else 'visible-colour-family-and-nearest-3d-region' if seen.any() else 'dominant-material-estimate',
        observedMaterialTexels=int(seen.sum()),inferredMaterialTexels=int(np.sum(valid&~seen)))
