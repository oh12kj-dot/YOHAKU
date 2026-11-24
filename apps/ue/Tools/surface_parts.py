"""Geometric parts for material consistency: thin members (legs, rails, frames) versus thick bodies (cushions,
carcasses), separated by local wall thickness rather than by creases, which generated meshes round off.

A small part (a leg) whose photographed texels mostly agree on one material takes that material everywhere,
so a few misregistered pixels of the neighbouring upholstery cannot paint blotches onto it."""
import numpy as np
from scipy.ndimage import distance_transform_edt,map_coordinates,binary_fill_holes

THICKNESS_CELLS=160          # voxels along the longest side (~1 cm for a 1.6 m sofa)
CLASS_RATIO=1.5              # members are at least this much thinner than the median surface
# Parts up to SMALL_PART of the surface take one material when their votes agree; the larger the part, the more
# agreement is required (a 5% leg at 60%, a 25% leg-and-rail assembly at 80%) so mixed members keep both.
SMALL_PART=.25
MAJORITY=((.05,.6),(.25,.8))
MIN_VOTES=64
SMOOTHING_RINGS=8
FRAGMENT=.003               # parts below this share of the surface are thickness flicker, not members

def welded(vertices,faces):
    """Atlas charts duplicate vertices along UV seams; weld by position for surface connectivity."""
    unique,inverse=np.unique(np.round(np.asarray(vertices,np.float64),6),axis=0,return_inverse=True)
    return unique,inverse.reshape(-1)[np.asarray(faces)]

def vertex_thickness(vertices,faces,cells=THICKNESS_CELLS):
    """Shape diameter: median length of a small cone of inward rays through the solid volume. Unlike an
    inscribed ball it stays large beside a body's convex edges, and a leg reads its own width."""
    import trimesh
    mesh=trimesh.Trimesh(vertices,faces,process=False)
    pitch=float(np.max(np.ptp(vertices,axis=0)))/cells
    grid=mesh.voxelized(pitch);inside=binary_fill_holes(grid.matrix).astype(np.float32);origin=grid.transform[:3,3]
    normals=np.asarray(mesh.vertex_normals,np.float64)
    helper=np.where(np.abs(normals[:,2:3])<.9,np.array([[0,0,1.]]),np.array([[1.,0,0]]))
    t1=np.cross(normals,helper);t1/=np.maximum(np.linalg.norm(t1,axis=1,keepdims=True),1e-12);t2=np.cross(normals,t1)
    spread=np.tan(np.deg2rad(25))
    directions=[-normals]+[-(normals+spread*s*t)/np.sqrt(1+spread**2) for t in (t1,t2) for s in (-1,1)]
    limit=int(np.ceil(np.linalg.norm(np.ptp(vertices,axis=0))/(pitch*.5)))
    lengths=[]
    for direction in directions:
        length=np.full(len(vertices),limit*pitch*.5);active=np.arange(len(vertices))
        for k in range(2,limit+1):
            if not len(active):break
            p=(vertices[active]+direction[active]*k*pitch*.5-origin)/pitch
            out=map_coordinates(inside,p.T,order=0,mode='constant',cval=0)<.5
            length[active[out]]=k*pitch*.5;active=active[~out]
        lengths.append(length)
    return np.maximum(np.median(np.stack(lengths),axis=0),pitch)

def otsu(values,weights):
    order=np.argsort(values);x=values[order];w=weights[order]
    cw=np.cumsum(w);cm=np.cumsum(w*x);total=cw[-1];mean=cm[-1]/total
    between=(mean*cw-cm)**2/np.maximum(cw*(total-cw),1e-12)
    i=int(np.argmax(between[:-1]))
    return float((x[i]+x[i+1])/2)

def face_parts(vertices,faces):
    """Part id per face and a report. Faces of one part share a thickness class and are edge-connected."""
    import trimesh
    from scipy.sparse import coo_matrix
    from scipy.sparse.csgraph import connected_components
    v,f=welded(vertices,faces)
    mesh=trimesh.Trimesh(v,f,process=False);area=mesh.area_faces
    thickness=vertex_thickness(v,f)[f].mean(axis=1);log=np.log(thickness)
    # Next to any edge of a thick body the inscribed ball is small; those narrow bands would cut a carcass into
    # pieces. A few rings of surface smoothing remove bands but keep long thin members (legs, rails).
    pairs=mesh.face_adjacency
    adjacency=coo_matrix((np.ones(2*len(pairs)),(np.r_[pairs[:,0],pairs[:,1]],np.r_[pairs[:,1],pairs[:,0]])),shape=(len(f),len(f))).tocsr()
    degree=np.asarray(adjacency.sum(axis=1)).ravel()
    for _ in range(SMOOTHING_RINGS):log=(log+adjacency@log)/(1+degree)
    thickness=np.exp(log)
    # Members are thin RELATIVE to the body: the two-class split is taken among faces thinner than the area-
    # weighted median only (a global split is unstable on legs / shell / cushion and may split shell from
    # cushion), and never above median/CLASS_RATIO.
    order=np.argsort(log);median=log[order][np.searchsorted(np.cumsum(area[order]),area.sum()/2)]
    lower=log<median
    split=min(otsu(log[lower],area[lower]),median-np.log(CLASS_RATIO)) if lower.sum()>=2 else median-np.log(CLASS_RATIO)
    thin=log<split
    low,high=np.exp(np.average(log[thin],weights=area[thin])) if thin.any() else 0,np.exp(np.average(log[~thin],weights=area[~thin])) if (~thin).any() else 0
    share=float(area[thin].sum()/area.sum())
    separated=bool(thin.any() and (~thin).any() and .02<=share<=.6)
    if not separated:thin[:]=False
    pairs=mesh.face_adjacency;same=thin[pairs[:,0]]==thin[pairs[:,1]];pairs=pairs[same]
    graph=coo_matrix((np.ones(len(pairs)),(pairs[:,0],pairs[:,1])),shape=(len(f),len(f)))
    count,labels=connected_components(graph,directed=False)
    labels=merge_fragments(labels,count,area,mesh.face_adjacency)
    _,labels=np.unique(labels,return_inverse=True);count=int(labels.max())+1
    fraction=np.bincount(labels,area,minlength=count)/area.sum()
    report=dict(thicknessClasses=separated,thinShare=share,thinMm=float(low),thickMm=float(high),parts=int(count),
        smallParts=int(np.sum(fraction<=SMALL_PART)),largestPart=float(fraction.max()))
    return labels,fraction,report

def merge_fragments(labels,count,area,adjacency):
    """Thickness flickers where a leg meets a body or at a leg's end; those fragments join the part they share
    the longest boundary with, smallest first."""
    labels=labels.copy();total=area.sum()
    for _ in range(3):
        size=np.bincount(labels,area,minlength=count)/total
        a,b=labels[adjacency[:,0]],labels[adjacency[:,1]];cross=a!=b
        if not cross.any():break
        pairs=np.concatenate([np.column_stack([a[cross],b[cross]]),np.column_stack([b[cross],a[cross]])])
        keys,shared=np.unique(pairs,axis=0,return_counts=True)
        target=np.arange(count)
        for p in np.argsort(size):
            if size[p]>=FRAGMENT or target[p]!=p:continue
            row=keys[:,0]==p
            if not row.any():continue
            neighbours=keys[row,1];best=neighbours[np.argmax(shared[row])]
            while target[best]!=best:best=target[best]
            if best!=p:target[p]=best
        for p in range(count):
            q=p
            while target[q]!=q:q=target[q]
            target[p]=q
        merged=target[labels]
        if np.array_equal(merged,labels):break
        labels=merged
    return labels

def part_map(faces,uv,resolution,labels):
    """Texel raster of the face's part id (-1 outside the atlas)."""
    from texture_baker import raster_positions
    corners=np.repeat(np.asarray(labels,np.float32)+1,3)[:,None].repeat(3,axis=1)
    face_uv=np.asarray(uv)[np.asarray(faces)].reshape(-1,2);face_tri=np.arange(len(face_uv)).reshape(-1,3)
    field,covered=raster_positions(corners,face_tri,face_uv,resolution)
    return np.where(covered.astype(bool),np.rint(field[:,:,0]).astype(np.int64)-1,-1)

def transfer_within_parts(assignments,seen,valid,positions,parts,fraction):
    """Unseen texels of a part that was photographed take the material of the nearest photographed texel of the
    SAME part (a hidden rear leg post continues its leg, not the seat bottom above it)."""
    from scipy.spatial import cKDTree
    moved=0
    # Large bodies keep the global transfer and the height-band rule: a few misregistered leg pixels on a seat
    # bottom must not spread over its hidden faces.
    for p in np.flatnonzero((fraction>=FRAGMENT)&(fraction<=SMALL_PART)):
        member=valid&(parts==p);known=member&seen;unknown=member&~seen
        if known.sum()<MIN_VOTES or not unknown.any():continue
        reference=np.flatnonzero(known.ravel());reference=reference[::max(1,len(reference)//100000)]
        tree=cKDTree(positions.reshape(-1,3)[reference]);_,nearest=tree.query(positions[unknown],workers=-1)
        labels=assignments.ravel()[reference][nearest];moved+=int(np.sum(assignments[unknown]!=labels));assignments[unknown]=labels
    return moved

def regularize(assignments,votes,parts,fraction,count):
    """Small parts whose confident votes agree on one material (>= MAJORITY) take it on every texel."""
    changed=0;enforced=0;members=[]
    valid=parts>=0
    for p in np.flatnonzero(fraction<=SMALL_PART):
        mask=valid&(parts==p);ballots=assignments[mask&votes]
        tally=np.bincount(ballots,minlength=count);winner=int(np.argmax(tally))
        required=next(share for size,share in MAJORITY if fraction[p]<=size)
        agreed=len(ballots)>=MIN_VOTES and tally[winner]>=len(ballots)*required
        if fraction[p]>=.01:members.append(dict(share=round(float(fraction[p]),3),votes=int(len(ballots)),tally=tally.tolist(),enforced=bool(agreed)))
        if not agreed:continue
        changed+=int(np.sum(mask&(assignments!=winner)));assignments[mask]=winner;enforced+=1
    return dict(enforcedParts=enforced,relabelledTexels=changed,members=members)
