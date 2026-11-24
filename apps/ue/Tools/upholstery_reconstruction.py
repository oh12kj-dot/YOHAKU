"""Closed, photo-constrained upholstered parts; no product-ID branches.

The operators are generic. A reviewed, source-bound recipe supplies the product
geometry and sewn curves. Hidden thickness/fullness remain declared estimates.
"""
import copy,hashlib
import numpy as np

ROLES=('seat','back-cushion','arm','base','back-support','leg')

def validate_recipe(recipe,source_hashes):
    if recipe.get('version')!=1 or recipe.get('reviewer')!='agent-visual-review':raise ValueError('Reviewed upholstery recipe required')
    size=np.asarray(recipe['sizeMm'],float)
    if size.shape!=(3,) or not np.isfinite(size).all() or size.min()<=0 or size.max()>30000:raise ValueError('Invalid recipe envelope')
    ids=set()
    for part in recipe['parts']:
        if part['id'] in ids or part['role'] not in ROLES:raise ValueError('Duplicate or unknown upholstered part')
        ids.add(part['id']);s=np.asarray(part['sizeMm'],float);c=np.asarray(part['centerMm'],float)
        if s.shape!=(3,) or c.shape!=(3,) or not np.isfinite(np.r_[s,c]).all() or s.min()<2 or s.max()>30000:raise ValueError('Invalid part dimensions')
        if not 0<=part.get('cornerRadiusMm',0)<s.min()/2+.001:raise ValueError('Invalid rounded part radius')
        if not -45<=part.get('reclineDegrees',0)<=45:raise ValueError('Invalid part rotation')
        obs=part['observations']
        if not obs or any(source_hashes.get(o['sourceId'])!=o['sourceSha256'] for o in obs):raise ValueError('Part photo provenance mismatch')
        lattice=part.get('deformationLattice')
        if lattice is not None:
            values=np.asarray(lattice['offsetsMm'],float)
            if lattice.get('surface') not in ('front','top') or values.ndim!=2 or min(values.shape)<3 or max(values.shape)>9 or not np.isfinite(values).all() or np.max(abs(values))>18:raise ValueError('Invalid local deformation lattice')
            if source_hashes.get(lattice['sourceId'])!=lattice['sourceSha256']:raise ValueError('Lattice photo provenance mismatch')
            if np.max(abs(np.r_[values[0],values[-1],values[:,0],values[:,-1]]))>1e-6:raise ValueError('Lattice edges must remain constrained')
            plane=[0,2] if lattice['surface']=='front' else [0,1]
            if any(np.max(abs(np.diff(values,axis=k)))/(s[plane[k]]/(values.shape[k]-1))>.25 for k in range(2)):raise ValueError('Lattice slope exceeds safe bound')
        for curve in part.get('seams',[]):
            if curve['sourceId'] not in source_hashes or curve['sourceSha256']!=source_hashes[curve['sourceId']]:raise ValueError('Seam provenance mismatch')
            points=np.asarray(curve['points'],float)
            if points.ndim!=2 or points.shape[1]!=2 or len(points)<2 or not np.isfinite(points).all() or np.abs(points).max()>1:raise ValueError('Invalid local seam curve')
            if curve['surface'] not in ('top','front') or not 0<=curve['depthMm']<=6 or not .2<=curve['widthMm']<=15 or not 0<=curve.get('pipingRadiusMm',0)<=1.5:raise ValueError('Invalid seam dimensions')
            if not 0<=curve.get('ridgeMm',0)<=3:raise ValueError('Invalid observed fold ridge')
            for name,limit in [('depthProfileMm',6),('widthProfileMm',15),('ridgeProfileMm',3)]:
                if name in curve:
                    profile=np.asarray(curve[name],float)
                    if profile.ndim!=2 or profile.shape[1]!=2 or not 2<=len(profile)<=16 or not np.isfinite(profile).all() or profile[0,0]!=0 or profile[-1,0]!=1 or np.any(np.diff(profile[:,0])<=0) or profile[:,1].min()<(0.2 if name=='widthProfileMm' else 0) or profile[:,1].max()>limit:raise ValueError('Invalid variable seam profile')
            if not 0<=curve.get('endFadeMm',0)<=80 or not 0<=curve.get('rollInMm',0)<=3:raise ValueError('Invalid seam termination')
    if not ids or len(ids)>32:raise ValueError('Invalid part count')
    for part in recipe['parts']:
        if any(x not in ids or x==part['id'] for x in part.get('supportPartIds',[])):raise ValueError('Invalid part support')

def rounded_points(points,size,radius):
    half=np.asarray(size,float)/2;core=np.clip(points,-half+radius,half-radius);d=points-core
    return core+d/np.maximum(np.linalg.norm(d,axis=1,keepdims=True),1e-9)*radius if radius else np.asarray(points).copy()

def curve_distance(points,curve):
    return curve_coordinates(points,curve)[0]

def curve_coordinates(points,curve):
    curve=np.asarray(curve,float);minimum=np.full(len(points),np.inf);along=np.zeros(len(points))
    lengths=np.linalg.norm(np.diff(curve,axis=0),axis=1);total=max(float(lengths.sum()),1e-9);start=0.
    for a,b,length in zip(curve[:-1],curve[1:],lengths):
        ab=b-a;t=np.clip((points-a)@ab/max(float(ab@ab),1e-9),0,1)
        distance=np.linalg.norm(points-a-t[:,None]*ab,axis=1);better=distance<minimum
        along[better]=(start+t[better]*length)/total;minimum=np.minimum(minimum,distance);start+=length
    return minimum,along,total

def deform(points,part):
    p=np.asarray(points,float).copy();half=np.asarray(part['sizeMm'],float)/2
    front=part['role']=='back-cushion';axis=1 if front else 2;other=[0,2] if front else [0,1]
    q=p[:,other]/half[other];mask=np.clip(p[:,axis]/half[axis],0,1)
    bulge=np.maximum(0,1-q[:,0]**4)*np.maximum(0,1-q[:,1]**4)*part.get('fullnessMm',0)
    displacement=bulge
    for seam in part.get('seams',[]):
        saxis=2 if seam['surface']=='top' else 1;plane=[0,1] if saxis==2 else [0,2]
        distance,along,length=curve_coordinates(p[:,plane],np.asarray(seam['points'])*half[plane])
        weight=np.clip(p[:,saxis]/half[saxis],0,1)
        def profile(name,default):
            values=seam.get(name)
            return default if values is None else np.interp(along,np.asarray(values)[:,0],np.asarray(values)[:,1])
        width=profile('widthProfileMm',seam['widthMm']);depth=profile('depthProfileMm',seam['depthMm']);ridge_height=profile('ridgeProfileMm',seam.get('ridgeMm',0))
        fade=np.clip(np.minimum(along,1-along)*length/max(seam.get('endFadeMm',0),1e-9),0,1) if seam.get('endFadeMm',0) else 1
        fade=fade*fade*(3-2*fade)
        groove=depth*np.exp(-(distance/width)**2)
        ridge=ridge_height*np.exp(-(distance/(width*2.4))**2)
        roll=seam.get('rollInMm',0)*np.exp(-(distance/(width*4.))**2)
        p[:,saxis]+=weight*fade*(ridge-groove-roll)
    p[:,axis]+=mask*displacement
    lattice=part.get('deformationLattice')
    if lattice:
        from scipy.ndimage import map_coordinates
        laxis=1 if lattice['surface']=='front' else 2;plane=[0,2] if laxis==1 else [0,1]
        values=np.asarray(lattice['offsetsMm'],float);q=np.clip(p[:,plane]/half[plane],-1,1)
        field=map_coordinates(values,((q+1)*.5*(np.array(values.shape)-1)).T,order=1,mode='nearest')
        p[:,laxis]+=np.clip(p[:,laxis]/half[laxis],0,1)*field
    angle=np.deg2rad(part.get('reclineDegrees',0));c,s=np.cos(angle),np.sin(angle)
    rotation=np.array([[1,0,0],[0,c,-s],[0,s,c]])
    return p@rotation.T+np.asarray(part['centerMm'])

def part_grid(part,axis):
    """Spend the existing vertex budget at observed straight seam profiles.

    Uniform 20mm steps can miss an entire 7mm groove. Shared per-axis knots
    preserve welded boundaries, while placing vertices at the groove and flanks.
    Oblique curves retain the ordinary grid; no new curve is invented.
    """
    half=np.asarray(part['sizeMm'],float)/2;n=int(part.get('divisions',[12,12,12])[axis])
    uniform=np.linspace(-1,1,n+1)
    if axis==0 and part.get('edgeConcentrationX'):uniform=np.sin(uniform*np.pi/2)
    knots=[-1.,1.]
    radius=part.get('cornerRadiusMm',0)
    if radius>0:
        # A coarse base/arm grid otherwise bridges the entire fillet with one
        # triangle and produces conspicuous facets under a grazing light.
        core=1-radius/half[axis];knots.extend([-core,core])
        if n>=5:
            shoulder=1-radius*.3/half[axis];knots.extend([-shoulder,shoulder])
    for seam in part.get('seams',[]):
        # A narrow front stitch must not consume the sparse height grid that
        # describes the cushion's rounded edge. Refine broad quilt surfaces.
        if seam['surface']!='top' and not seam.get('refineGrid'):continue
        plane=[0,1] if seam['surface']=='top' else [0,2]
        if axis not in plane:continue
        values=np.asarray(seam['points'])[:,plane.index(axis)]
        if np.ptp(values)>1e-6:continue
        center=float(values[0]);width=seam['widthMm']/half[axis]
        knots.extend(np.clip([center-width,center,center+width],-1,1))
    knots=np.unique(np.round(knots,10)).tolist()
    if len(knots)>n+1:raise ValueError('Observed seam profiles exceed grid budget')
    # Move the nearest available existing nodes only. Unrelated corner samples
    # stay in place, unlike redistributing the complete grid around the seams.
    grid=uniform.copy();available=list(range(n+1))
    for knot in knots:
        pick=min(available,key=lambda i:abs(uniform[i]-knot));grid[pick]=knot;available.remove(pick)
    return np.sort(grid)*half[axis]

def rounded_mesh(part):
    """Six compatible broad-face grids. Shared edges weld into a closed surface."""
    import trimesh
    size=np.asarray(part['sizeMm'],float);half=size/2
    div=np.asarray(part.get('divisions',[12,12,12]),int)
    if div.shape!=(3,) or div.min()<2 or div.max()>96:raise ValueError('Invalid part tessellation')
    vertices=[];faces=[];grids=[part_grid(part,k) for k in range(3)]
    for axis in range(3):
        other=[a for a in range(3) if a!=axis];a,b=other
        for sign in [-1,1]:
            reverse=np.cross(np.eye(3)[a],np.eye(3)[b])[axis]*sign<0
            u=grids[a];w=grids[b];uu,ww=np.meshgrid(u,w,indexing='ij')
            p=np.zeros((uu.size,3));p[:,axis]=sign*half[axis];p[:,a]=uu.ravel();p[:,b]=ww.ravel();start=len(vertices)
            vertices.extend(p)
            for i in range(div[a]):
                for j in range(div[b]):
                    x=start+i*(div[b]+1)+j;y=x+div[b]+1
                    for f in [[x,y,y+1],[x,y+1,x+1]]:
                        faces.append(f[::-1] if reverse else f)
    p=rounded_points(np.asarray(vertices),size,part.get('cornerRadiusMm',0));p=deform(p,part)
    mesh=trimesh.Trimesh(p,np.asarray(faces),process=False);mesh.merge_vertices(digits_vertex=6)
    if not mesh.is_watertight or not mesh.is_winding_consistent:raise ValueError('Upholstered part is not closed')
    return mesh

def observed_surface_normals(world,part,report,surface=None):
    """Evaluate the reviewed broad-face shape below the triangle grid spacing.

    This is a differential of the recorded geometry, not luminance-to-height.
    Only the observed top/front interior receives this normal contribution.
    """
    scale=np.asarray(report['envelopeScale']);origin=np.asarray(report['origin'])
    angle=np.deg2rad(part.get('reclineDegrees',0));c,s=np.cos(angle),np.sin(angle)
    rotation=np.array([[1,0,0],[0,c,-s],[0,s,c]])
    local=(np.asarray(world)/scale+origin-np.asarray(part['centerMm']))@rotation
    axis=1 if (surface=='front' or (surface is None and part['role']=='back-cushion')) else 2;plane=[0,2] if axis==1 else [0,1]
    half=np.asarray(part['sizeMm'])/2;radius=part.get('cornerRadiusMm',0)
    interior=np.all(abs(local[:,plane])<half[plane]-radius-1,axis=1)&(local[:,axis]>0)
    base=local.copy();base[:,axis]=half[axis]
    derivatives=[]
    for k in plane:
        a=base.copy();b=base.copy();a[:,k]+=.1;b[:,k]-=.1
        derivatives.append((deform(a,part)-deform(b,part))*scale/.2)
    normal=np.cross(*derivatives)*(1 if axis==2 else -1)
    normal/=np.maximum(np.linalg.norm(normal,axis=1,keepdims=True),1e-9)
    return normal,interior

def tube_mesh(points,radius,closed=False):
    import trimesh
    points=np.asarray(points,float);n=len(points);rings=[];previous=None;sides=4
    for i,p in enumerate(points):
        tangent=points[(i+1)%n]-points[(i-1)%n] if closed else points[min(i+1,n-1)]-points[max(i-1,0)]
        tangent/=max(np.linalg.norm(tangent),1e-9);right=np.cross(tangent,[0,0,1] if abs(tangent[2])<.9 else [0,1,0]);right/=np.linalg.norm(right)
        if previous is not None and previous@right<0:right=-right
        previous=right;up=np.cross(tangent,right)
        rings.extend(p+radius*(np.cos(a)*right+np.sin(a)*up) for a in np.linspace(0,2*np.pi,sides,endpoint=False))
    faces=[]
    for i in range(n if closed else n-1):
        j=(i+1)%n
        for k in range(sides):
            l=(k+1)%sides;faces.extend([[i*sides+k,j*sides+k,j*sides+l],[i*sides+k,j*sides+l,i*sides+l]])
    if not closed:
        rings.extend([points[0],points[-1]])
        for k in range(sides):faces.extend([[n*sides,k,(k+1)%sides],[n*sides+1,(n-1)*sides+(k+1)%sides,(n-1)*sides+k]])
    m=trimesh.Trimesh(np.asarray(rings),np.asarray(faces),process=False);m.fix_normals();return m

def seam_mesh(part,seam):
    half=np.asarray(part['sizeMm'],float)/2;axis=2 if seam['surface']=='top' else 1;other=[0,1] if axis==2 else [0,2]
    curve=np.asarray(seam['points'])*half[other];length=np.linalg.norm(np.diff(curve,axis=0),axis=1);ends=np.r_[0,np.cumsum(length)]
    t=np.linspace(0,ends[-1],min(96,max(8,int(ends[-1]/12))))
    points=np.zeros((len(t),3));points[:,axis]=half[axis]
    for k in range(2):points[:,other[k]]=np.interp(t,ends,curve[:,k])
    points=deform(rounded_points(points,part['sizeMm'],part.get('cornerRadiusMm',0)),part)
    return tube_mesh(points,seam['pipingRadiusMm'])


def build_part_graph(recipe):
    import trimesh
    meshes=[];labels=[];diagnostics=[]
    for i,part in enumerate(recipe['parts']):
        if part['role']=='leg':
            size=np.asarray(part['sizeMm']);mesh=trimesh.creation.cylinder(radius=min(size[:2])/2,height=size[2],sections=16);mesh.apply_translation(part['centerMm'])
        else:mesh=rounded_mesh(part)
        start=sum(len(m.faces) for m in meshes);meshes.append(mesh);labels.extend([i]*len(mesh.faces))
        for seam in part.get('seams',[]):
            if seam.get('pipingRadiusMm',0)>0:
                m=seam_mesh(part,seam);meshes.append(m);labels.extend([i]*len(m.faces))
        diagnostics.append(dict(id=part['id'],role=part['role'],watertight=mesh.is_watertight,faceRange=[start,len(labels)]))
    merged=trimesh.util.concatenate(meshes);v=np.asarray(merged.vertices);f=np.asarray(merged.faces)
    if len(f)>48000:raise ValueError('Structured body exceeds reserved face budget')
    low,high=v.min(0),v.max(0);target=np.asarray(recipe['sizeMm']);scale=target/(high-low)
    if np.max(np.abs(scale-1))>.08:raise ValueError('Parts do not match reviewed outer dimensions')
    origin=np.array([(low[0]+high[0])/2,(low[1]+high[1])/2,low[2]])
    v=(v-origin)*scale
    return v,f,np.asarray(labels,np.int32),dict(parts=diagnostics,envelopeScale=scale.tolist(),origin=origin.tolist(),bodyFaces=len(f),method='closed-photo-reviewed-part-graph',estimated=recipe['estimated'])

def fit_parts(recipe,observations,cameras):
    """Bounded landmark fit; unobserved parameters are never freely optimized."""
    from scipy.optimize import least_squares
    from photo_camera import project
    result=copy.deepcopy(recipe);index={p['id']:p for p in result['parts']};keys=[]
    for o in observations:
        if o['partId'] not in index or o['sourceId'] not in cameras:raise ValueError('Unknown part landmark')
        if o['partId'] not in keys:keys.append(o['partId'])
    if not keys:return result,dict(status='reviewed-initialization-only',reason='no-independent-point-landmarks')
    def residual(x):
        values=[]
        for o in observations:
            p=copy.deepcopy(index[o['partId']]);delta=x[keys.index(o['partId'])*2:keys.index(o['partId'])*2+2];p['centerMm']=(np.array(p['centerMm'])+np.array([delta[0],0,delta[1]])).tolist()
            local=np.asarray(o['localNormalizedPoint'],float)*np.array(p['sizeMm'])/2
            xy,_=project(deform(rounded_points(local[None],p['sizeMm'],p.get('cornerRadiusMm',0)),p),cameras[o['sourceId']])
            values.extend((xy[0]-o['imagePixels']).tolist())
        values.extend((x/10).tolist())
        return values
    before=np.array(residual(np.zeros(len(keys)*2)));fit=least_squares(residual,np.zeros(len(keys)*2),bounds=(-20,20),loss='soft_l1',max_nfev=40)
    if np.linalg.norm(fit.fun)>=np.linalg.norm(before):return result,dict(status='retained-no-landmark-improvement')
    for i,key in enumerate(keys):index[key]['centerMm']=(np.array(index[key]['centerMm'])+np.array([fit.x[i*2],0,fit.x[i*2+1]])).tolist()
    return result,dict(status='bounded-landmark-fit',initialResidual=float(np.linalg.norm(before)),finalResidual=float(np.linalg.norm(fit.fun)))
