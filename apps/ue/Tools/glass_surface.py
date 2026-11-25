"""Which triangles of a finished model are glass: the generator's own opacity on its surface (ADR-043 section 11 C)."""
import numpy as np

OPAQUE=.65                     # generated opacity below this is see-through (sound products: 1.0 everywhere)
MIN_AREA=.004                  # share of the surface one pane needs; smaller spots are noise
PANE=.03                       # share of the size: the pane's other side, not what lies behind it
HOLLOW=.7                      # share of a pane that must show a real inside (or nothing at all) behind it
RAYS=80
GROW=6;GROW_FLAT=.985;GROW_STEP=.0015;GROW_ALPHA=.97

def _adjacent(f):
    e=np.sort(np.concatenate([f[:,[0,1]],f[:,[1,2]],f[:,[2,0]]]),axis=1);owner=np.tile(np.arange(len(f)),3)
    order=np.lexsort((e[:,1],e[:,0]));e,owner=e[order],owner[order];same=(e[1:]==e[:-1]).all(1);return owner[:-1][same],owner[1:][same]

def _first_hit(origin,direction,a,e1,e2,normal,near,skip):
    """+1: a surface facing the ray lies behind the pane, 0: nothing, -1: the back of a surface (no inside there)."""
    p=np.cross(direction,e2);det=np.sum(e1*p,axis=1);ok=np.abs(det)>1e-12;inv=np.where(ok,1/np.where(ok,det,1),0);t=origin-a;u=np.sum(t*p,axis=1)*inv;q=np.cross(t,e1);w=(q@direction)*inv;x=np.sum(e2*q,axis=1)*inv
    hit=np.flatnonzero(ok&(u>=0)&(w>=0)&(u+w<=1)&(x>near)&~skip)
    return 0 if not len(hit) else (1 if normal[hit[np.argmin(x[hit])]]@direction<0 else -1)

def glass_faces(v,f,field):
    """(sorted triangle indices, report). `field` in the frame of v, with the opacity as its sixth value. Triangle winding may
    point either way (closed surfaces: measured)."""
    values=np.asarray(field['values'],np.float32)
    if values.shape[1]<6 or not (values[:,5]<OPAQUE).any():return [],dict(panes=0)
    from scipy.spatial import cKDTree
    from scipy.sparse import coo_matrix
    from scipy.sparse.csgraph import connected_components
    v=np.asarray(v,float);f=np.asarray(f,np.int64)
    _,weld=np.unique(np.round(v,3),axis=0,return_inverse=True);welded=weld.ravel()[f]
    a,b,c=v[f[:,0]],v[f[:,1]],v[f[:,2]];cross=np.cross(b-a,c-a);area=np.linalg.norm(cross,axis=1)/2;normal=cross/np.maximum(2*area,1e-12)[:,None]
    if np.sum(a*cross)<0:normal=-normal
    size=float(np.ptp(v,axis=0).max())
    _,near=cKDTree(np.asarray(field['points'],np.float32)).query((a+b+c)/3,k=8,workers=-1);alpha=values[:,5][near].mean(1);glass=alpha<OPAQUE
    i,j=_adjacent(welded)
    for _ in range(3):
        votes=np.bincount(i,glass[j],len(f))+np.bincount(j,glass[i],len(f));count=np.bincount(i,minlength=len(f))+np.bincount(j,minlength=len(f));glass=np.where(votes*2>count,True,np.where(votes*2<count,False,glass))
    if not glass.any():return [],dict(panes=0)
    keep=glass[i]&glass[j];_,part=connected_components(coo_matrix((np.ones(keep.sum(),np.int8),(i[keep],j[keep])),shape=(len(f),len(f))),directed=False)
    share=np.bincount(part,area*glass)/area.sum();panes=[k for k in np.flatnonzero(share>=MIN_AREA/2)];chosen=np.zeros(len(f),bool);report=[];rng=np.random.default_rng(0)
    candidates=np.isin(part,panes)&glass
    for k in panes:
        own=np.flatnonzero((part==k)&glass);pick=rng.choice(own,min(RAYS,len(own)),replace=False,p=area[own]/area[own].sum()) if len(own)>RAYS else own
        seen=np.array([_first_hit((a[t]+b[t]+c[t])/3,-normal[t],a,b-a,c-a,normal,PANE*size,candidates) for t in pick]);hollow=float((seen>=0).mean());used=bool(hollow>=HOLLOW)
        report.append(dict(share=round(float(share[k]),4),inside=round(hollow,2),used=used))
        if used:chosen[own]=True
    # The pane goes on to its frame: flat triangles beside it, also where the generator's opacity fades or is mixed.
    if chosen.any():
        centre=(a+b+c)/3
        for _ in range(GROW):
            for one,two in ((i,j),(j,i)):
                flat=chosen[one]&~chosen[two]&(np.sum(normal[one]*normal[two],axis=1)>GROW_FLAT)&(np.abs(np.sum((centre[two]-centre[one])*normal[one],axis=1))<GROW_STEP*size)&(alpha[two]<GROW_ALPHA);chosen[two[flat]]=True
    # One-sided leftovers would show through to a solid back: panes count only together.
    if area[chosen].sum()<MIN_AREA*area.sum():chosen[:]=False
    return np.flatnonzero(chosen).tolist(),dict(panes=len(report),share=round(float(area[chosen].sum()/area.sum()),4),parts=report)
