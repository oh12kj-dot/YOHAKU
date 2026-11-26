"""Deep narrow openings the generator made but the photo does not show (NORA: a slot through the counter's front edge).

The shape comes from one photo. Where the finished shape, seen from that photo's registered camera, has a narrow pit much
deeper than the surface all around it, the photo must show its outline: a real slot, hole or gap between parts has a line
at each side, an invented one has none across its ends; and a real recess that deep is in shadow, while the photo shows
an invented one as light as the surface around it. Such a pit is covered at the depth of the surrounding surface and
the skin is wrapped again, so it closes as if it had never been there."""
import numpy as np
from scipy import ndimage as nd

DEPTH_MM=12            # deeper than the surface around it (a groove between drawers is shallower)
WIDE_MM=70             # narrow: its smaller width (an open shelf is wider)
ENCLOSED=.9            # share of its rim that is surface nearer than it (not a corner of a larger recess)
SMALLEST_PX=30         # pits smaller than this in the 1024 photo are not decided
REACH=4                # px along the outline's normal where the photo's line may lie (registration error)
LINE=.25               # share of the photo's strong lines a line must reach
ALONG=.8               # |cos| between the photo's line and the outline
SEEN=.35               # share of each side direction of the outline the photo must show
SIDE_PX=8              # a side direction shorter than this is not judged
COVER_PX=3             # the cover reaches this far over the rim
SKIP=1                 # px beyond a pit's end left out (its rounded rim)
DARK=5.                # CIELAB lightness: a real recess this much darker in the photo than around it is in shadow
SOLID=.95              # share of the pit the photo shows the product in (not the background through a gap)

def depth_view(points,camera):
    """Depth along the camera's axis per pixel (NaN where nothing is seen)."""
    return float(camera['distance'])-(points-np.asarray(camera['target']))@np.asarray(camera['normal'])

def pits(z,mm_per_px):
    """(labels, count, opened depth): enclosed pits deeper than DEPTH_MM and narrower than WIDE_MM."""
    hit=np.isfinite(z);deep=np.where(hit,z,np.nanmax(z)+1);r=max(2,int(round(WIDE_MM/2/mm_per_px)))
    opened=nd.grey_opening(deep,size=(2*r+1,2*r+1))
    labels,count=nd.label(hit&(deep-opened>DEPTH_MM));return labels,count,opened

def photo_lines(photo):
    """(strength, cos, sin, strong) of the photo's lines on a white background."""
    import photo_registration as PR
    a=photo[:,:,3];layers=[photo[:,:,j]*a+1-a for j in range(3)];s,c,n=PR._edges(layers,1.3)
    return s,c,n,float(np.quantile(s[a>.8],.97))

def seen_sides(region,lines):
    """Share of the outline the photo shows a line along, for its left/right ends and its top/bottom sides."""
    s,c,n,strong=lines;outline=region&~nd.binary_erosion(region);g=nd.gaussian_filter(region.astype(float),1.5);gy,gx=np.gradient(g)
    oy,ox=np.nonzero(outline);nx,ny=gx[oy,ox],gy[oy,ox];length=np.hypot(nx,ny)+1e-12;nx,ny=nx/length,ny/length;ok=np.zeros(len(oy),bool);h,w=region.shape
    for t in range(-REACH,REACH+1):
        y=np.clip(np.rint(oy+ny*t).astype(int),0,h-1);x=np.clip(np.rint(ox+nx*t).astype(int),0,w-1)
        ok|=(s[y,x]>strong*LINE)&(np.abs(c[y,x]*nx+n[y,x]*ny)>ALONG)
    ends=np.abs(nx)>np.abs(ny);return {side:round(float(ok[m].mean()),3) for side,m in (('ends',ends),('sides',~ends)) if m.sum()>=SIDE_PX}

def beyond_ends(region,deep,shown):
    """For each pit pixel, the first pixels past the pit's two ends along its long axis (SKIP more beyond its rim) where
    the surface is shown: (index arrays y, x, distance, found) for each end. `deep`: pixels of any pit."""
    ys,xs=np.nonzero(region);c=np.cov(np.vstack([xs,ys]));w,e=np.linalg.eigh(c);dx,dy=e[:,-1];h,wd=region.shape
    reach=int(np.hypot(np.ptp(xs),np.ptp(ys)))+4+2*SKIP;ends=[]
    for sign in (1,-1):
        run=np.zeros(len(xs));fy=np.zeros(len(xs),int);fx=np.zeros(len(xs),int);dist=np.zeros(len(xs));found=np.zeros(len(xs),bool)
        for step in range(1,reach):
            x=np.rint(xs+sign*dx*step).astype(int);y=np.rint(ys+sign*dy*step).astype(int);ok=(x>=0)&(x<wd)&(y>=0)&(y<h);x,y=x.clip(0,wd-1),y.clip(0,h-1)
            run=np.where(ok&~deep[y,x]&shown[y,x],run+1,0);take=~found&(run>SKIP);fy[take],fx[take],dist[take]=y[take],x[take],step;found|=take
        ends.append((fy,fx,dist,found))
    return ys,xs,ends

def bridged(z,region,deep):
    """Depth across a pit from the surface beyond its two ends: along its long axis, straight from one side to the other."""
    ys,xs,((ay,ax,da,fa),(by,bx,db,fb))=beyond_ends(region,deep,np.isfinite(z));a=np.where(fa,z[ay,ax],np.nan);b=np.where(fb,z[by,bx],np.nan)
    both=fa&fb;value=np.where(both,(a*db+b*da)/np.where(both,da+db,1),np.where(fa,a,b));level=np.full(z.shape,np.nan);level[ys,xs]=value;return level

def shade(region,deep,photo):
    """How much darker (CIELAB lightness) the photo is inside a pit than on the shown surface just around it."""
    from skimage.color import rgb2lab
    shown=photo[:,:,3]>.5;inner=nd.binary_erosion(region,iterations=1)&shown;ring=nd.binary_dilation(region,iterations=6)&~nd.binary_dilation(region,iterations=2)&shown&~deep
    if inner.sum()<5 or ring.sum()<5:return None
    L=lambda m:float(np.median(rgb2lab(np.clip(photo[m][:,:3],0,1)[None])[0][:,0]))
    return round(L(ring)-L(inner),1)

def invented(points,camera,photo):
    """(mask of pixels to cover, their cover depth, report) for the pits the photo does not show. Points and camera in mm."""
    z=depth_view(points,camera);hit=np.isfinite(z)
    if hit.sum()<SMALLEST_PX:return np.zeros(z.shape,bool),z,dict(pits=[],covered=0)
    mm_per_px=float(np.nanmedian(z))/float(camera['focal']);labels,count,opened=pits(z,mm_per_px);lines=None;cover=np.zeros(z.shape,bool);found=[];level=np.full(z.shape,np.nan)
    for i in range(1,count+1):
        region=labels==i
        if region.sum()<SMALLEST_PX:continue
        rim=nd.binary_dilation(region,iterations=2)&~region&hit
        if not rim.sum() or float((z[rim]<np.median(z[region])-DEPTH_MM).mean())<ENCLOSED:continue
        lines=lines or photo_lines(photo);sides=seen_sides(region,lines);solid=float((photo[:,:,3][region]>.5).mean());dark=shade(region,labels>0,photo)
        ys,xs=np.nonzero(region);row=dict(box=[int(xs.min()),int(ys.min()),int(xs.max()),int(ys.max())],pixels=int(region.sum()),depthMm=round(float(np.median((z-opened)[region]))),seen=sides,solid=round(solid,3),darker=dark)
        # A real recess this deep is in shadow; where the photo shows the surface as light as around it, it runs on.
        row['covered']=bool(sides) and min(sides.values())<SEEN and solid>=SOLID and dark is not None and dark<DARK;found.append(row)
        if row['covered']:cover|=region;level=np.where(region,bridged(z,region,labels>0),level)
    return cover,level,dict(pits=found,covered=sum(r['covered'] for r in found),mmPerPixel=round(mm_per_px,3))

def inside_pits(xy,depth,cover,level,seen):
    """Which points (pixel xy, depth in mm) lie inside a covered pit: behind its cover and no farther than its floor, so
    the far side of the product seen through the same pixels is not among them."""
    h,w=cover.shape;x=np.clip(np.rint(xy[:,0]).astype(int),0,w-1);y=np.clip(np.rint(xy[:,1]).astype(int),0,h-1)
    return cover[y,x]&(depth>np.nan_to_num(level[y,x],nan=np.inf)+DEPTH_MM/2)&(depth<=np.nan_to_num(seen[y,x],nan=-np.inf)+DEPTH_MM/2)

def cover_sheet(cover,level,z,camera):
    """(vertices, faces) of a sheet over the covered pixels and COVER_PX around them, at the depth of the surface around."""
    hit=np.isfinite(z);grow=nd.binary_dilation(cover,iterations=COVER_PX)&hit;near=nd.distance_transform_edt(~cover,return_distances=False,return_indices=True)
    # Around the pit the cover never stands in front of the surface there.
    depth=np.where(cover,level,np.where(grow,np.fmax(level[near[0],near[1]],z),np.nan))
    # Pixel corners: a corner takes the mean depth of its covered pixels.
    h,w=cover.shape;total=np.zeros((h+1,w+1));count=np.zeros((h+1,w+1));d=np.where(grow&np.isfinite(depth),depth,0);g=grow&np.isfinite(depth)
    for dy in (0,1):
        for dx in (0,1):total[dy:dy+h,dx:dx+w]+=d;count[dy:dy+h,dx:dx+w]+=g
    corner=count>0;index=np.full((h+1,w+1),-1);index[corner]=np.arange(corner.sum());cy,cx=np.nonzero(corner);zc=total[corner]/count[corner]
    right,up,normal=(np.asarray(camera[k],float) for k in ('right','up','normal'));eye=np.asarray(camera['target'],float)+normal*camera['distance'];f=float(camera['focal']);c=camera['center']
    v=eye-normal*zc[:,None]+right*((cx-.5-c[0])/f*zc)[:,None]+up*((c[1]-(cy-.5))/f*zc)[:,None]
    py,px=np.nonzero(g);a,b,q,r=index[py,px],index[py,px+1],index[py+1,px+1],index[py+1,px]
    return v,np.concatenate([np.stack([a,b,q],1),np.stack([a,q,r],1)])
