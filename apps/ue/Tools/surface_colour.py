"""The generator's own colour of the product, all the way round and free of the photo's light (ADR-043 section 10).

It decides WHICH material every place of the surface is, also where no photo looks (black legs stay black at the back).
The photographs still decide the exact colour and give the visible detail."""
import numpy as np
MERGE=13.             # weighted CIELAB distance below which two colours are one material (grain, knots, weave)
LIGHTNESS=.6          # a material's own shade differs more in lightness than in hue
METAL=25.             # metallic 0..1 expressed in the same units
CELL=.012             # share of the object's size: colour is grouped per cell of this size
MIN_SHARE=.0015       # share of the surface: smaller colours are details of their surroundings, not materials
STARTS=24
MAJORITY=24           # neighbouring samples that vote on a texel's material

def lab(rgb):
    from multiview_photos import srgb_to_lab
    return srgb_to_lab(np.clip(np.asarray(rgb,np.float64),0,1).reshape(-1,3))

def feature(rgb,metal):
    f=lab(rgb);f[:,0]*=LIGHTNESS
    return np.column_stack([f,np.clip(np.asarray(metal,np.float64).ravel(),0,1)*METAL])

def sample(field,positions,normals,valid,size):
    """Colour, metallic and roughness of every valid texel, from the generator's surface voxels just outside it."""
    from scipy.spatial import cKDTree
    points=np.asarray(field['points'],np.float32);values=np.asarray(field['values'],np.float32)
    where=positions[valid]+normals[valid]*.002*size
    distance,near=cKDTree(points).query(where,k=4,workers=-1)
    weight=1/np.maximum(distance,size*1e-4)**2;weight/=weight.sum(1,keepdims=True)
    out=np.zeros((*valid.shape,5),np.float32);out[valid]=np.einsum('ij,ijk->ik',weight.astype(np.float32),values[near][:,:,:5])
    return np.clip(out,0,1)

def materials(colour,positions,valid,size):
    """(label per texel, list of materials). Colours are grouped on cells of one colour, so a seam between two materials
    does not become a third one."""
    from scipy.spatial import cKDTree
    points=positions[valid];values=colour[valid];step=max(1,len(points)//600000);p=points[::step];c=values[::step]
    f=feature(c[:,:3],c[:,3])
    _,cell,count=np.unique(np.floor(p/(CELL*size)).astype(np.int32),axis=0,return_inverse=True,return_counts=True);cell=cell.ravel();n=len(count)
    mean=np.column_stack([np.bincount(cell,f[:,k],n)/count for k in range(4)])
    spread=np.sqrt(sum(np.bincount(cell,(f[:,k]-mean[cell,k])**2,n)/count for k in range(4)))
    pure=(count>=4)&(spread<MERGE*.45)
    if pure.sum()<20:pure=count>=1
    m=mean[pure];w=count[pure].astype(np.float64);total=w.sum()
    # Farthest-first starts, weighted k-means, then merging of near centres.
    centres=[np.average(m,axis=0,weights=w)];d=np.linalg.norm(m-centres[0],axis=1)
    while len(centres)<STARTS and d.max()>MERGE*.6:
        centres.append(m[int(np.argmax(d*np.sqrt(np.minimum(w,np.median(w)*4))))]);d=np.minimum(d,np.linalg.norm(m-centres[-1],axis=1))
    centres=np.array(centres)
    for _ in range(15):
        own=np.argmin(np.linalg.norm(m[:,None]-centres[None],axis=2),axis=1)
        centres=np.array([np.average(m[own==k],axis=0,weights=w[own==k]) if (own==k).any() else centres[k] for k in range(len(centres))])
    mass=np.bincount(own,w,len(centres));keep=mass>0;centres,mass=centres[keep],mass[keep]
    def weighted(i,j):return (centres[i]*mass[i]+centres[j]*mass[j])/(mass[i]+mass[j])
    while len(centres)>1:
        gap=np.linalg.norm(centres[:,None]-centres[None],axis=2);gap[np.arange(len(gap)),np.arange(len(gap))]=np.inf
        i,j=np.unravel_index(np.argmin(gap),gap.shape);tiny=mass/total<MIN_SHARE
        if gap[i,j]>=MERGE:
            if not tiny.any():break
            i=int(np.argmin(np.where(tiny,mass,np.inf)));j=int(np.argmin(gap[i]))
            centres=np.delete(centres,i,axis=0);mass=np.delete(mass,i);continue
        centres[i]=weighted(i,j);mass[i]+=mass[j];centres=np.delete(centres,j,axis=0);mass=np.delete(mass,j)
    first=np.argmin(np.linalg.norm(f[:,None]-centres[None],axis=2),axis=1).astype(np.int32)
    tree=cKDTree(p);_,near=tree.query(p,k=min(MAJORITY,len(p)),workers=-1);k=len(centres)
    for _ in range(2):
        votes=np.zeros((len(p),k),np.int16)
        for j in range(near.shape[1]):votes[np.arange(len(p)),first[near[:,j]]]+=1
        first=np.argmax(votes,axis=1).astype(np.int32)
    _,nearest=tree.query(points,workers=-1);labels=np.full(valid.shape,-1,np.int32);labels[valid]=first[nearest]
    found=[]
    for i in range(k):
        mine=first==i
        if not mine.any():continue
        found.append(dict(label=i,share=float(mine.mean()),rgb=np.median(c[mine,:3],axis=0).tolist(),metallic=float(np.median(c[mine,3])),roughness=float(np.median(c[mine,4]))))
    found.sort(key=lambda r:-r['share']);index=np.full(k,-1)
    for i,r in enumerate(found):index[r.pop('label')]=i
    labels[valid]=index[labels[valid]]
    return labels,found

GRAIN_CELL=.015;GRAIN_SIGMA=4.;GRAIN_RANGE=(.6,1.5)
def grain(colour,labels,positions,normals,valid,size):
    """Per-channel variation of the generated colour within its material and facing: wood grain, knots and boards. What
    varies more slowly than about a tenth of the product is light and is divided out."""
    from scipy.ndimage import gaussian_filter,map_coordinates
    out=np.ones((*valid.shape,3),np.float32);p=positions[valid];low=p.min(0)-GRAIN_CELL*size*2
    at=(p-low)/(GRAIN_CELL*size);shape=tuple(np.ceil(at.max(0)).astype(int)+3);n=normals[valid];axis=np.argmax(np.abs(n),axis=1);face=axis*2+(n[np.arange(len(n)),axis]>0)
    c=colour[valid][:,:3].astype(np.float64);l=labels[valid];result=np.ones((len(p),3),np.float32);cell=np.rint(at).astype(int);flat=np.ravel_multi_index(cell.T,shape);total=int(np.prod(shape))
    for i in np.unique(l):
        for k in range(6):
            m=(l==i)&(face==k)
            if m.sum()<200:continue
            smooth=lambda values:gaussian_filter(np.bincount(flat[m],values,total).reshape(shape),GRAIN_SIGMA,truncate=2.5)
            weight=np.maximum(map_coordinates(smooth(np.ones(int(m.sum()))),at[m].T,order=1),1e-9)
            for j in range(3):result[m,j]=c[m,j]/np.maximum(map_coordinates(smooth(c[m,j]),at[m].T,order=1)/weight,.02)
    out[valid]=np.clip(result,*GRAIN_RANGE);return out

def photo_labels(labels,positions,valid,project,zbuffer,tolerance,foreground,count):
    """Which material each photo pixel shows, through the registered camera: shares (H,W,count), softened at the borders."""
    from scipy.ndimage import distance_transform_edt,gaussian_filter
    h,w=foreground.shape;p=positions[valid];l=labels[valid]
    xy,depth=project(p);x=np.rint(xy[:,0]).astype(int);y=np.rint(xy[:,1]).astype(int)
    ok=(x>=0)&(x<w)&(y>=0)&(y<h);x,y,l,depth=x[ok],y[ok],l[ok],depth[ok]
    ok=1/depth>=zbuffer[y,x]-tolerance;x,y,l=x[ok],y[ok],l[ok]
    votes=np.zeros((h*w,count),np.int32);np.add.at(votes,(y*w+x,l),1)
    best=votes.argmax(1).reshape(h,w);known=votes.sum(1).reshape(h,w)>0
    if not known.any():return None
    near=distance_transform_edt(~known,return_distances=False,return_indices=True);best=best[near[0],near[1]]
    share=np.stack([gaussian_filter((best==i).astype(np.float32),1.5) for i in range(count)],-1)
    return share*foreground[:,:,None],best

def lit_levels(level,usual):
    """Quantiles that stand for a material's own colour. Where its shaded side is much darker than its lit side, the
    shade is not the colour (a sofa's dark inner back beside its lit seat)."""
    a,b=np.quantile(level,(.3,.9));return (.6,.8) if b>a*1.6 else usual

def observed(photo,best,foreground,count):
    """Photographed colour of each material, from the inside of its area (None where the photo shows too little of it)."""
    from scipy.ndimage import binary_erosion
    out=[]
    for i in range(count):
        area=(best==i)&foreground;inner=binary_erosion(area,iterations=4)
        if inner.sum()<400:inner=binary_erosion(area,iterations=2)
        if inner.sum()<200:out.append(None);continue
        values=photo[:,:,:3][inner];level=values@np.array([.2126,.7152,.0722]);low,high=np.quantile(level,(.35,.85))
        out.append(np.median(values[(level>=low)&(level<=high)],axis=0))
    return out

SAME_MATERIAL=20.;SAME_HUE=18.;ONE_WOOD_LIGHTNESS=45.;UNSEEN_SHARE=.05
def merge_shades(labels,found,seen_colour,kind_list,samples=()):
    """One wood in light and in shade is one wood: the generator leaves some shade inside boxes and under tops. Where the
    photo answers know a single wood, every wood of its hue is that wood."""
    one_wood=sum(s['kind']=='wood' for s in samples)==1
    target=list(range(len(found)))
    colours=np.array([c if c is not None else f['rgb'] for c,f in zip(seen_colour,found)],np.float64);L=lab(colours);hue=np.degrees(np.arctan2(L[:,2],L[:,1]));chroma=np.hypot(L[:,1],L[:,2])
    for i in range(1,len(found)):
        for j in range(i):
            if target[j]!=j or kind_list[i][0]!=kind_list[j][0] or kind_list[i][0] not in ('wood','fabric','leather'):continue
            turn=abs((hue[i]-hue[j]+180)%360-180)
            alike=(turn<SAME_HUE and min(chroma[i],chroma[j])>=6) or max(chroma[i],chroma[j])<6
            if alike and one_wood and kind_list[i][0]=='wood' and abs(L[i,0]-L[j,0])<ONE_WOOD_LIGHTNESS:target[i]=j;break
            if alike and np.linalg.norm((L[i]-L[j])*np.array([LIGHTNESS,1,1]))<SAME_MATERIAL and abs(L[i,0]-L[j,0])<26:target[i]=j;break
    # A large neutral area no photo shows (the underside of a wooden top) is the wood around it, not an invented plastic.
    if kind_list[0][0]=='wood':
        for i in range(1,len(found)):
            if target[i]==i and kind_list[i]==('plastic',None) and seen_colour[i] is None and found[i]['share']>=UNSEEN_SHARE:target[i]=0
    keep=[i for i in range(len(found)) if target[i]==i];index=np.array([keep.index(target[i]) for i in range(len(found))])
    merged=labels.copy();merged[labels>=0]=index[labels[labels>=0]]
    for i,j in enumerate(target):
        if i!=j:found[j]['share']+=found[i]['share']
    return merged,keep,index

def kinds(found,seen_colour,samples,text_kind=None):
    """What each material is made of. Photo answers are matched by colour; the generator's metallic value decides metal."""
    from material_synthesis import plausible
    result=[]
    for i,row in enumerate(found):
        colour=np.asarray(seen_colour[i] if seen_colour[i] is not None else row['rgb'],np.float64);f=feature(colour[None],[0])[0]
        best=None
        for j,s in enumerate(samples):
            d=float(np.linalg.norm(feature(np.asarray(s['meanRgb'])[None],[0])[0]-f))+(8. if s['kind'] in ('glass','other') else 0.)+(12. if s['kind']=='metal' and row['metallic']<.3 else 0.)
            if best is None or d<best[0]:best=(d,j)
        kind=samples[best[1]]['kind'] if best and best[0]<MERGE*1.6 else None;sample=best[1] if kind else None
        if row['metallic']>.6 and row['roughness']<.75 and kind not in ('fabric','leather','wood'):kind,sample='metal',sample if kind=='metal' else None
        if kind is None:
            rgb=np.asarray(row['rgb'])
            # A wood-coloured part the photo answer left out (a thin rail) is wood unless it is metallic.
            chroma=float(np.hypot(*lab(colour[None])[0,1:]))
            kind='wood' if chroma>=12 and row['metallic']<.4 and plausible('wood',colour) and plausible('wood',rgb) else 'fabric' if row['roughness']>.85 and any(s['kind']=='fabric' for s in samples) else 'plastic'
        result.append((kind,sample))
    return result
