"""Opt-in photo-evidenced finishing. No whole-product RGB is transferred to UVs.

Material patches stay within verified source ROIs. Local fittings are reconstructed
as geometry from observations; source photo pixels are not their output texture.
All geometric thickness and unresolved material properties remain estimates.
"""
from pathlib import Path
import hashlib,json
import numpy as np
from PIL import Image,ImageOps
from scipy.ndimage import label,find_objects,gaussian_filter,map_coordinates,distance_transform_edt
from material_synthesis import interior_patch,seamless_tile,PARAMETERS
from reconstruction_recipe import atomic_json,collision_parts,clean_surface

MODE='photo-evidenced-material-v2'

def checked_box(box,size):
    if len(box)!=4 or any(type(x) is not int for x in box):raise ValueError('Noninteger evidence box')
    x0,y0,x1,y1=box;w,h=size
    if not (0<=x0<x1<=w and 0<=y0<y1<=h):raise ValueError('Evidence box outside source')
    return box

def closeup_patch(rgb,proposal):
    """Retain grain, exclude macro contours. The VLM rectangle is a search bound only."""
    h,w=rgb.shape[:2];x0,y0,x1,y1=checked_box(proposal,(w,h));crop=rgb[y0:y1,x0:x1]
    smooth=gaussian_filter(crop,(10,10,0));chroma=smooth/np.maximum(smooth.sum(2,keepdims=True),.05)
    cy,cx=crop.shape[0]//2,crop.shape[1]//2
    anchor=np.median(chroma[max(0,cy-16):cy+16,max(0,cx-16):cx+16].reshape(-1,3),axis=0)
    light=smooth.mean(2);gy,gx=np.gradient(light)
    mask=(np.linalg.norm(chroma-anchor,axis=2)<.06)&(light>.10)&(light<.9)&(np.hypot(gx,gy)<.002)
    distances=distance_transform_edt(np.pad(mask,1))[1:-1,1:-1];y,x=np.unravel_index(np.argmax(distances),mask.shape)
    half=min(128,int(distances[y,x]/np.sqrt(2))-1)
    if half<24:raise ValueError('No grain-preserving interior remains in proposed closeup')
    box=[int(x0+x-half),int(y0+y-half),int(x0+x+half),int(y0+y+half)]
    return rgb[box[1]:box[3],box[0]:box[2]],box

def dark_plate(image,proposal):
    """Pixel corroboration, constrained to VLM-proposed fitting ROI, not global dark search."""
    rgb=np.asarray(image,np.float32)/255;h,w=rgb.shape[:2]
    x0,y0,x1,y1=checked_box(proposal,(w,h));pad=max(3,round((y1-y0)*.6))
    x0=max(0,x0-pad);y0=max(0,y0-pad);x1=min(w,x1+pad);y1=min(h,y1+pad)
    crop=rgb[y0:y1,x0:x1];light=crop.mean(2)
    mask=(light<.25)&(np.ptp(crop,axis=2)<.12)
    labels,count=label(mask);found=[]
    for i,s in enumerate(find_objects(labels),1):
        if s is None:continue
        ys,xs=s;bh,bw=ys.stop-ys.start,xs.stop-xs.start;area=int(np.sum(labels[s]==i))
        if 3<=bw/max(bh,1)<=14 and area>=24 and bw>=12 and area/(bw*bh)>.35:
            found.append((area,[x0+xs.start,y0+ys.start,x0+xs.stop,y0+ys.stop]))
    if not found:raise ValueError('No compact elongated dark fitting inside proposed ROI')
    return max(found)[1]

def prepare(source,analysis,refined,out,groups=None):
    """Bind recorded local AI results to immutable photos and constrained material samples."""
    job=json.loads((source/'job.json').read_text(encoding='utf-8-sig'))
    inventory={p['id']:p for p in json.loads((source/'photo-selection.json').read_text(encoding='utf-8'))['photos'] if p.get('file')}
    primary=json.loads((analysis/'execution.json').read_text(encoding='utf-8'))['reference']
    selected={};images={}
    def bind(ident):
        if ident in selected:return images[ident]
        row=inventory[ident];path=source/row['file']
        if hashlib.sha256(path.read_bytes()).hexdigest()!=row['sha256']:raise ValueError('Source evidence hash mismatch')
        with Image.open(path) as im:im=ImageOps.exif_transpose(im).convert('RGB')
        selected[ident]=dict(id=ident,file=row['file'],sha256=row['sha256'],pixels=list(im.size));images[ident]=im
        return im
    main=bind(primary);parts=json.loads((refined/'parts.json').read_text(encoding='utf-8'))
    if any(part['sourceId']!=primary for part in parts):
        raise ValueError('Refined regions refer to another reference photograph')
    aux=json.loads((refined/'auxiliary.json').read_text(encoding='utf-8'))
    # Material closeups and connector photographs are corroborated by independent
    # finish and closeup questions. They are never geometry conditioning images.
    closeups=[r for r in aux if r['result']['sameFinish'] and r['result']['isCloseup']]
    material_photos=[r for r in closeups if r['result']['materialOnly'] and not r['result']['electricalPlate']]
    connector_photos=[r for r in closeups if r['result']['electricalPlate']]
    grouping=json.loads(Path(groups).read_text(encoding='utf-8')) if groups is not None else None
    samples=[];regions=[];rejected=[];tiles=[]
    # Individual parts keep identities even when both are the same material kind.
    for part in parts:
        b=part['roiPixels'];kind=part['kind'];role=part['role']
        if not part['result']['present'] or role=='port':continue
        # Reject the VLM's tendency to answer "whole sofa" for "base".
        original=part['discoveryPixels'];area=lambda q:(q[2]-q[0])*(q[3]-q[1])
        if area(b)>area(original)*2.5:
            rejected.append(dict(id=part['id'],reason='verification-box-expanded-beyond-proposed-part'));continue
        try:
            checked_box(b,main.size)
            normalized=[round(v*1000/(main.width if k%2==0 else main.height)) for k,v in enumerate(b)]
            patch,pixels=interior_patch(np.asarray(main,np.float32)/255,np.ones((main.height,main.width)),normalized,strict_roi=True)
        except ValueError as e:
            rejected.append(dict(id=part['id'],reason=str(e)))
            if role!='leg':continue
            checked_box(b,main.size);x0,y0,x1,y1=b
            rgb=np.asarray(main,np.float32)[y0:y1,x0:x1]/255
            values=rgb.reshape(-1,3);values=values[np.mean(values,axis=1)<.3]
            if len(values)<16:continue
            mean=np.median(values,axis=0)
            regions.append(dict(id=part['id'],sourceId=primary,sampleIndex=len(samples),roiPixels=b,status='verified-observation',role=role))
            samples.append(dict(kind=kind,samplePixels=[],sampleSha256='',meanRgb=mean.tolist(),tileScaleMm=180.,status='colour-estimate-insufficient-sample'))
            tiles.append(np.broadcast_to(mean,(256,256,3)).copy());continue
        scale=float(np.clip((pixels[2]-pixels[0])*job['source']['dimensions']['widthMm']/(main.width*.80),30,2000))
        sample=dict(kind=kind,samplePixels=pixels,sampleSha256=hashlib.sha256(np.uint8(np.rint(patch*255)).tobytes()).hexdigest(),meanRgb=np.median(patch.reshape(-1,3),axis=0).tolist(),tileScaleMm=scale,status='observed-interior-sample')
        regions.append(dict(id=part['id'],sourceId=primary,sampleIndex=len(samples),roiPixels=b,status='verified-observation',role=role))
        samples.append(sample);tiles.append(seamless_tile(patch))
    if not samples:raise ValueError('No verified material region')
    # The largest clean closeup patch replaces only the dominant upholstery tile;
    # per-part low-frequency colours remain distinct. Its scale stays estimated.
    patches=[]
    for row in material_photos:
        im=bind(row['id']);rgb=np.asarray(im,np.float32)/255
        try:
            if grouping and row['id']==grouping['sources'][1] and 'materialBox' in grouping['result']:
                norm=grouping['result']['materialBox'];b=[round(v*(im.width if k%2==0 else im.height)/1000) for k,v in enumerate(norm)];checked_box(b,im.size)
                patch,b=closeup_patch(rgb,b)
            else:patch,b=interior_patch(rgb,np.ones(rgb.shape[:2]),[100,100,900,900],strict_roi=True)
            patches.append((patch.shape[0]*patch.shape[1],row['id'],patch,b))
        except ValueError as e:rejected.append(dict(id=row['id'],reason=str(e)))
    if patches:
        _,ident,patch,b=max(patches,key=lambda p:p[0])
        if min(patch.shape[:2])>=64:
            # Preserve the observed coarse/fine grain spectrum of a clean patch.
            illumination=gaussian_filter(patch,(max(16,patch.shape[0]/3),max(16,patch.shape[1]/3),0))
            albedo=np.clip(patch-illumination+np.median(patch.reshape(-1,3),axis=0),0,1)
            side=min(albedo.shape[:2]);y=(albedo.shape[0]-side)//2;x=(albedo.shape[1]-side)//2
            tile=np.asarray(Image.fromarray(np.uint8(albedo[y:y+side,x:x+side]*255)).resize((256,256),Image.Resampling.LANCZOS),np.float32)/255
            for k in range(10):
                a=.5*(1-k/10);left=tile[:,k].copy();right=tile[:,-1-k].copy();tile[:,k]=left*(1-a)+right*a;tile[:,-1-k]=right*(1-a)+left*a
                top=tile[k].copy();bottom=tile[-1-k].copy();tile[k]=top*(1-a)+bottom*a;tile[-1-k]=bottom*(1-a)+top*a
            tile[-1]=tile[0];tile[:,-1]=tile[:,0]
        else:tile=seamless_tile(patch)
        patchmean=np.median(patch.reshape(-1,3),axis=0)
        for i,s in enumerate(samples):
            if s['kind']=='fabric':
                # Reconstruct shared microstructure while keeping part colour.
                tiles[i]=np.clip(tile-patchmean+np.array(s['meanRgb']),0,1)
        closeup_material=dict(sourceId=ident,roiPixels=b,sampleSha256=hashlib.sha256(np.uint8(np.rint(patch*255)).tobytes()).hexdigest(),scaleStatus='estimated-from-whole-part-not-calibrated')
    else:closeup_material=None
    if grouping is not None:
        if primary not in grouping['sources']:raise ValueError('Material grouping reference mismatch')
        for ident in grouping['sources']:bind(ident)
        if grouping['result']['sameUpholstery']:
            indices=[i for i,s in enumerate(samples) if s['kind']=='fabric']
            if indices:
                target=np.median([samples[i]['meanRgb'] for i in indices],axis=0)
                template=tiles[indices[0]];template_mean=np.median(template.reshape(-1,3),axis=0)
                shared=np.clip(template-template_mean+target,0,1)
                for i in indices:tiles[i]=shared.copy()
    details=[]
    proposed=next((p for p in parts if p['role']=='port'),None)
    if proposed and connector_photos:
        row=connector_photos[0];bind(row['id'])
        try:
            box=dark_plate(main,proposed['discoveryPixels'])
            details.append(dict(id='electrical-plate',type='electrical-port-plate',sourceId=primary,roiPixels=box,status='verified-observation',supportSourceId=row['id'],connectors=row.get('port',{}),placement=None,meshVertexRange=[],meshFaceRange=[]))
        except ValueError as e:rejected.append(dict(id='electrical-plate',reason=str(e)))
    evidence=dict(version=1,sources=list(selected.values()),regions=regions,details=details,implementationHash=hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),closeupMaterial=closeup_material,
                  materialGroups=grouping,geometry=dict(method='bounded-surface-detail-refinement',initialShape='retained-or-fresh-hunyuan',hiddenShape='unverified'),
                  analysis=dict(discovery=json.loads((analysis/'discovery.json').read_text(encoding='utf-8')),cropReview=parts,auxiliaryReview=aux))
    plan=dict(mode=MODE,sourceId=primary,sourceSha256=inventory[primary]['sha256'],sourcePixels=list(main.size),samples=samples,rejected=rejected,
              estimated=['roughness','metallic','microsurface-normal','hidden-material-regions','physical-texture-scale','fitting-thickness'],analysis=dict(surfaceEvidence=evidence))
    for i,tile in enumerate(tiles):Image.fromarray(np.uint8(np.rint(tile*255))).save(out/f'evidence-tile-{i}.png')
    atomic_json(out/'material-plan.json',plan)
    return plan

def source_coordinates(camera,preparation,points):
    from photo_camera import project
    xy,depth=project(points,camera)
    crop=preparation['cropPixels'];offset=preparation['offsetPixels'];fg=preparation['foregroundPixels']
    return (xy-np.array(offset))*np.array([(crop[2]-crop[0])/fg[0],(crop[3]-crop[1])/fg[1]])+np.array(crop[:2]),depth

def project_to_surface(box,camera,prep,vertices,faces):
    """Ray/triangle intersection at the observed fitting centre, CPU and bounded."""
    from photo_camera import project
    center=np.array([(box[0]+box[2])/2,(box[1]+box[3])/2]);crop=prep['cropPixels'];fg=prep['foregroundPixels'];off=prep['offsetPixels']
    xy=(center-np.array(crop[:2]))*np.array([fg[0]/(crop[2]-crop[0]),fg[1]/(crop[3]-crop[1])])+off
    origin=np.array(camera['target'])+np.array(camera['normal'])*camera['distance']
    direction=-np.array(camera['normal'])+np.array(camera['right'])*(xy[0]-camera['center'][0])/camera['focal']-np.array(camera['up'])*(xy[1]-camera['center'][1])/camera['focal'];direction/=np.linalg.norm(direction)
    a,b,c=vertices[faces[:,0]],vertices[faces[:,1]],vertices[faces[:,2]];e1=b-a;e2=c-a
    h=np.cross(np.broadcast_to(direction,e2.shape),e2);det=np.sum(e1*h,axis=1);ok=np.abs(det)>1e-10;inv=np.zeros_like(det);inv[ok]=1/det[ok]
    s=origin-a;u=inv*np.sum(s*h,axis=1);q=np.cross(s,e1);v=inv*(q@direction);distance=inv*np.sum(e2*q,axis=1)
    ok &= (u>=0)&(v>=0)&(u+v<=1)&(distance>0)
    if not ok.any():raise ValueError('Detail ray does not intersect generated surface')
    ti=np.flatnonzero(ok)[np.argmin(distance[ok])];point=origin+direction*distance[ti]
    normal=np.cross(e1[ti],e2[ti]);normal/=np.linalg.norm(normal)
    if normal@np.array(camera['normal'])<0:normal=-normal
    right=np.array([1.,0,0]);right-=normal*(right@normal);right/=np.linalg.norm(right);up=np.cross(right,normal)
    if up[2]<0:up=-up
    _,depth=project(np.array([point]),camera);mm=depth[0]/camera['focal']*(crop[2]-crop[0])/fg[0]
    size=np.array([box[2]-box[0],box[3]-box[1]])*mm
    return point,normal,right,up,size

def registered_visibility(vertices,faces,points,camera,canvas):
    from photo_camera import project
    from multiview_texture import depth_buffer
    projected,z=project(vertices,camera)
    buffer=depth_buffer(projected[:,0],projected[:,1],z,faces,(canvas,canvas),True)
    xy,depth=project(points,camera)
    surface=map_coordinates(buffer,[xy[:,1],xy[:,0]],order=0,mode='constant',cval=np.inf)
    tolerance=max(np.ptp(vertices,axis=0))*.001/np.min(z)**2
    return (depth>0)&(1/np.maximum(depth,1e-6)>=surface-tolerance)

def plate_mesh(center,normal,right,up,size,connectors):
    """Rounded plate plus independently modelled connector recesses; no photo decal."""
    import trimesh
    objects=[];colors=[]
    def rounded(width,height,depth,point,color,radius):
        # Extruded capsule polygon; stable topology without an optional triangulator.
        polygon=[]
        radius=min(radius,width/2,height/2)
        for cx,cy,start in [(width/2-radius,height/2-radius,0),(-width/2+radius,height/2-radius,90),(-width/2+radius,-height/2+radius,180),(width/2-radius,-height/2+radius,270)]:
            for angle in np.linspace(start,start+90,8):
                a=np.deg2rad(angle);polygon.append([cx+radius*np.cos(a),cy+radius*np.sin(a)])
        p=np.array(polygon);n=len(p);local=np.vstack([np.column_stack([p,np.zeros(n)]),np.column_stack([p,np.full(n,depth)]),[[0,0,0],[0,0,depth]]]);f=[]
        for i in range(n):
            j=(i+1)%n;f.extend([[2*n,i,j],[2*n+1,n+j,n+i],[i,n+i,n+j],[i,n+j,j]])
        world=point+local[:,0,None]*right+local[:,1,None]*up+local[:,2,None]*normal
        mesh=trimesh.Trimesh(world,np.asarray(f),process=False);mesh.fix_normals();objects.append(mesh);colors.extend([color]*len(mesh.faces))
    w,h=size;rounded(w,h,2.,center,[.035,.038,.04],h*.45)
    ac=max(0,min(4,int(connectors.get('socketCount',0))));usb=max(0,min(4,int(connectors.get('usbCount',0))))
    total=ac+int(usb>0)
    if total:
        for i in range(total):
            point=center+right*((i-(total-1)/2)*w/(total+.6))+up*h*.05+normal*2.1
            rounded(w/(total+1.8),h*.57,.5,point,[.012,.014,.015],h*.05)
            if i<ac:
                for sign in [-1,1]:rounded(w*.012,h*.33,.1,point+right*sign*w/(total+1.8)*.28+normal*.6,[.28,.29,.28],.2)
            elif usb:rounded(w*.07,h*.18,.1,point+normal*.6,[.10,.11,.11],.4)
    return trimesh.util.concatenate(objects),np.asarray(colors)

def fitting_support(vertices,point,normal,right,up,size):
    delta=np.asarray(vertices)-point;depth=delta@normal
    footprint=(np.abs(delta@right)<=size[0]/2)&(np.abs(delta@up)<=size[1]/2)&(np.abs(depth)<20)
    # Place the rigid fitting in front of the observed rough support surface,
    # rather than through a bulge left by the initial generated fitting.
    offset=max(0.,float(depth[footprint].max())) if footprint.any() else 0.
    return point+normal*(offset+.7)

def refine_geometry(vertices,faces,plan,out,texture_records,cameras):
    """Only camera-supported additions; no unsupported inflation of hidden cushions."""
    import trimesh
    vertices=np.asarray(vertices);faces=np.asarray(faces);body_faces=len(faces);added=[];facecolors=[]
    evidence=plan['analysis']['surfaceEvidence']
    for detail in evidence['details']:
        camera=next((c for c in cameras if c['id']==detail['sourceId'] and c['accepted']),None)
        prep=next((p['preparation'] for p in texture_records if p['id']==detail['sourceId']),None)
        if camera is None or prep is None:
            detail.update(status='unresolved',placement=None);continue
        try:
            point,normal,right,up,size=project_to_surface(detail['roiPixels'],camera['camera'],prep,vertices,faces)
            if not (15<size[0]<np.ptp(vertices[:,0])*.4 and 3<size[1]<100):raise ValueError('Detail physical scale implausible')
            # Local mesh noise must not turn a front-facing plate sideways.
            if normal@np.array(camera['camera']['normal'])<.5:raise ValueError('Detail surface faces away from observation')
            point=fitting_support(vertices,point,normal,right,up,size)
            m,fc=plate_mesh(point,normal,right,up,size,detail['connectors'])
            startv=len(vertices);startf=len(faces);vertices=np.vstack([vertices,m.vertices]);faces=np.vstack([faces,m.faces+startv]);facecolors.extend(fc)
            detail.update(placement=dict(center=point.tolist(),normal=normal.tolist(),right=right.tolist(),up=up.tolist(),sizeMm=[*size.tolist(),3.],status='estimated-depth-and-thickness-from-registered-photo'),meshVertexRange=[startv,len(vertices)],meshFaceRange=[startf,len(faces)])
            added.append(detail['id'])
        except ValueError as error:detail.update(status='unresolved',placement=None,reason=str(error))
    if len(faces)>50000:
        # Budget is reserved by the caller before adding features; never decimate
        # small fittings along with the whole sofa after reconstruction.
        raise ValueError('Refinement exceeded declared face budget')
    evidence['geometry'].update(addedDetails=added,baseFaces=body_faces,finalFaces=len(faces))
    atomic_json(out/'material-plan.json',plan)
    return vertices,faces,body_faces,np.asarray(facecolors)

def bake_materials(vertices,faces,plan,out,texture_records,cameras,body_faces,detail_colors,resolution=1024,face_samples=None,surface_parts=None,detail_material=False,photos=None):
    import xatlas,trimesh
    from texture_baker import raster_positions
    atlas=xatlas.Atlas();atlas.add_mesh(vertices.astype(np.float32),faces.astype(np.uint32));pack=xatlas.PackOptions();pack.resolution=resolution;pack.padding=6;atlas.generate(pack_options=pack)
    mapping,tri,uv=atlas[0];v=vertices[mapping];f=np.asarray(tri,np.int64)
    positions,coverage=raster_positions(v.astype(np.float32),f,uv,resolution);valid=coverage.astype(bool)
    mesh=trimesh.Trimesh(v,f,process=False);normals,_=raster_positions(np.asarray(mesh.vertex_normals,np.float32),f,uv,resolution)
    samples=plan['samples'];evidence=plan['analysis']['surfaceEvidence'];regions=evidence['regions']
    dominant=next((i for i,s in enumerate(samples) if s['kind']=='fabric'),0);assign=np.full(valid.shape,dominant,np.int32);observed=np.zeros(valid.shape,bool)
    primary=next((c for c in cameras if c['id']==plan['sourceId'] and c['accepted']),None)
    if primary:
        prep=next(p['preparation'] for p in texture_records if p['id']==plan['sourceId'])
        xy,depth=source_coordinates(primary['camera'],prep,positions.reshape(-1,3));xy=xy.reshape((*valid.shape,2));depth=depth.reshape(valid.shape)
        visible=registered_visibility(v,f,positions.reshape(-1,3),primary['camera'],prep['canvasPixels']).reshape(valid.shape)
        ray=np.array(primary['camera']['normal']);front=((normals@ray)>.25)&visible
        # Specific small parts override broader regions. No nearest-colour labels.
        for r in sorted(regions,key=lambda r:(r['roiPixels'][2]-r['roiPixels'][0])*(r['roiPixels'][3]-r['roiPixels'][1]),reverse=True):
            x0,y0,x1,y1=r['roiPixels'];mask=valid&front&(xy[:,:,0]>=x0)&(xy[:,:,0]<x1)&(xy[:,:,1]>=y0)&(xy[:,:,1]<y1)
            assign[mask]=r['sampleIndex'];observed|=mask
        # Infer the finish of geometrically continuous feet only below the
        # observed leg tops. This never propagates a local port onto hidden faces.
        for r in regions:
            if r['role']!='leg':continue
            seen_leg=valid&observed&(assign==r['sampleIndex'])
            if np.sum(seen_leg)<8:continue
            upper=float(np.quantile(positions[:,:,2][seen_leg],.98))
            infer=valid&~observed&(positions[:,:,2]<=upper)
            assign[infer]=r['sampleIndex']
    if face_samples is not None:
        if len(face_samples)!=body_faces or min(face_samples)<0 or max(face_samples)>=len(samples):raise ValueError('Invalid explicit face material binding')
        expanded=np.zeros((len(f)*3,3),np.float32)
        expanded[:body_faces*3]=np.repeat(np.asarray(face_samples,np.float32)+1,3)[:,None]
        face_uv=uv[f].reshape(-1,2);face_tri=np.arange(len(face_uv)).reshape(-1,3)
        ids,_=raster_positions(expanded,face_tri,face_uv,resolution);body=ids[:,:,0]>.5
        assign[body]=np.rint(ids[:,:,0][body]).astype(np.int32)-1
    colors=np.zeros((*valid.shape,3),np.float32);normalmap=np.broadcast_to(np.array([.5,.5,1.],np.float32),colors.shape).copy();roughness=np.full(valid.shape,.65,np.float32);metallic=np.zeros(valid.shape,np.float32);counts=[]
    fabric_mask=np.zeros(valid.shape,np.float32)
    material_patches=[];material_mean=np.zeros(colors.shape,np.float32);fitting=np.zeros(valid.shape,bool)
    if detail_material:
        from surface_detail import verified_patches
        material_patches=verified_patches(out,plan)
    panel_ids=None
    if detail_material and surface_parts is not None:
        expanded=np.zeros((len(f)*3,3),np.float32);expanded[:body_faces*3]=np.repeat(np.asarray(surface_parts[1],np.float32)+1,3)[:,None]
        field,_=raster_positions(expanded,np.arange(len(f)*3).reshape(-1,3),uv[f].reshape(-1,2),resolution)
        panel_ids=np.rint(field[:,:,0]).astype(np.int32)
    for i,sample in enumerate(samples):
        mask=valid&(assign==i);points=positions[mask];ns=normals[mask];axes=np.argmax(np.abs(ns),axis=1);coords=np.zeros((len(points),2))
        for axis,pair in [(0,(1,2)),(1,(0,2)),(2,(0,1))]:coords[axes==axis]=points[axes==axis][:,pair]
        tile=np.asarray(Image.open(out/f'evidence-tile-{i}.png'),np.float32)/255
        if detail_material and sample['kind']=='fabric':
            from surface_detail import separate_color,sample_nonperiodic,color_variants
            phase=(i*.371,i*.613) if panel_ids is None else np.column_stack([panel_ids[mask]*.371,panel_ids[mask]*.613])
            c=sample_nonperiodic(color_variants(tile,material_patches),coords,max(sample['tileScaleMm'],1),phase=phase);fabric_mask[mask]=1
        else:
            coord=(coords/max(sample['tileScaleMm'],1)*np.array([tile.shape[1]-1,tile.shape[0]-1])).T[::-1];c=np.stack([map_coordinates(tile[:,:,k],coord,order=1,mode='grid-wrap') for k in range(3)],axis=1)
        colors[mask]=c;material_mean[mask]=np.mean(c,axis=0) if len(c) else 0;rough,metal,_,_=PARAMETERS[sample['kind']]
        group=evidence.get('materialGroups')
        if sample['kind']=='fabric' and group and group['result']['surface']=='leather-like':
            rough={'matte':.7,'satin':.52,'glossy':.32,'unknown':.65}[group['result']['sheen']]
        if regions[i]['role']=='leg' and max(sample['meanRgb'])<.3:
            rough=.48;metal=0. # visible dark coating, not exposed reflective metal
        # Keep grain signal for roughness, but do not equate albedo luminance with height.
        luminance=c@np.array([.2126,.7152,.0722]);contrast=luminance-float(np.mean(tile@np.array([.2126,.7152,.0722])))
        roughness[mask]=rough if detail_material else np.clip(rough-contrast*.45,.18,.98);metallic[mask]=metal
        counts.append(dict(id=regions[i]['id'],kind=sample['kind'],texels=int(mask.sum()),observedTexels=int(np.sum(mask&observed))))
    # Reserve exact face regions for procedurally reconstructed fittings. Their
    # colours never come from a source photo; none can duplicate on the back.
    if len(detail_colors):
        # Raster per-face constants using an unshared copy to avoid interpolation.
        fv=v[f].reshape(-1,3);ff=np.arange(len(fv)).reshape(-1,3);fu=uv[f].reshape(-1,2)
        values=np.zeros((len(fv),3),np.float32);flags=np.zeros((len(fv),3),np.float32)
        for j in range(body_faces,len(f)):
            values[j*3:j*3+3]=detail_colors[j-body_faces];flags[j*3:j*3+3]=1
        dc,_=raster_positions(values,ff,fu,resolution);df,_=raster_positions(flags,ff,fu,resolution);mask=df[:,:,0]>.5
        fitting=mask;colors[mask]=dc[mask];roughness[mask]=.42;metallic[mask]=0;fabric_mask[mask]=0
    if surface_parts is not None:
        from upholstery_reconstruction import observed_surface_normals
        recipe,part_ids,report=surface_parts
        # Match Native's position-welded area normals and UV tangent frames.
        unique,inverse=np.unique(v,axis=0,return_inverse=True)
        smooth=np.zeros_like(unique);tangent=np.zeros_like(v);bitangent=np.zeros_like(v)
        e1=v[f[:,1]]-v[f[:,0]];e2=v[f[:,2]]-v[f[:,0]];cross=np.cross(e1,e2)
        # The exported Native mesh flips V below. Its bitangent consequently
        # flips too; encode against that final frame, not xatlas's source UVs.
        exported_uv=np.column_stack([uv[:,0],1-uv[:,1]])
        d1=exported_uv[f[:,1]]-exported_uv[f[:,0]];d2=exported_uv[f[:,2]]-exported_uv[f[:,0]];det=d1[:,0]*d2[:,1]-d1[:,1]*d2[:,0]
        safe=abs(det)>1e-12;u=np.zeros_like(e1);w=np.zeros_like(e1)
        u[safe]=(e1[safe]*d2[safe,1,None]-e2[safe]*d1[safe,1,None])/det[safe,None]
        w[safe]=(e2[safe]*d1[safe,0,None]-e1[safe]*d2[safe,0,None])/det[safe,None]
        for k in range(3):
            np.add.at(smooth,inverse[f[:,k]],cross);np.add.at(tangent,f[:,k],u);np.add.at(bitangent,f[:,k],w)
        n=smooth[inverse];n/=np.maximum(np.linalg.norm(n,axis=1,keepdims=True),1e-9)
        tangent-=n*np.sum(tangent*n,axis=1,keepdims=True);tangent/=np.maximum(np.linalg.norm(tangent,axis=1,keepdims=True),1e-9)
        b=np.cross(n,tangent);b*=np.where(np.sum(b*bitangent,axis=1)<0,-1,1)[:,None]
        frames=[]
        for values in [tangent,b,n]:
            field,_=raster_positions(values.astype(np.float32),f,uv,resolution)
            field/=np.maximum(np.linalg.norm(field,axis=2,keepdims=True),1e-9);frames.append(field)
        expanded=np.zeros((len(f)*3,3),np.float32);expanded[:body_faces*3]=np.repeat(np.asarray(part_ids,np.float32)+1,3)[:,None]
        ids,_=raster_positions(expanded,np.arange(len(f)*3).reshape(-1,3),uv[f].reshape(-1,2),resolution)
        for i,part in enumerate(recipe['parts']):
            if not part.get('seams'):continue
            mask=valid&(abs(ids[:,:,0]-(i+1))<.1)
            for surface in sorted({s['surface'] for s in part['seams']}):
                analytic,interior=observed_surface_normals(positions[mask],part,report,surface)
                # Restrict to the broad face: corner rounding remains mesh-derived.
                interior&=np.sum(analytic*frames[2][mask],axis=1)>.7
                encoded=np.column_stack([np.sum(analytic*frame[mask],axis=1) for frame in frames])
                encoded/=np.maximum(np.linalg.norm(encoded,axis=1,keepdims=True),1e-9)
                values=normalmap[mask];values[interior]=encoded[interior]*.5+.5;normalmap[mask]=values
        evidence['geometry']['surfaceNormals']='differential-of-reviewed-shape-on-observed-broad-faces-not-photo-luminance'
    photo_detail_report=None
    if primary and photos is not None:
        # Registered primary photo: its grain, creases and seams (lighting divided out) on visible faces.
        from multiview_texture import photo_detail,DETAIL_MODE
        from material_synthesis import PHOTO_RELIEF
        from photo_camera import project
        canvas_xy,_=project(positions.reshape(-1,3),primary['camera']);canvas_xy=canvas_xy.reshape((*valid.shape,2))
        ratio=photo_detail(photos[plan['sourceId']])
        detail=np.stack([map_coordinates(ratio[:,:,k],[canvas_xy[:,:,1],canvas_xy[:,:,0]],order=1,mode='constant',cval=1) for k in range(3)],-1)
        unit=normals/np.maximum(np.linalg.norm(normals,axis=2,keepdims=True),1e-8)
        weight=np.clip(((unit@ray)-.25)/.35,0,1)*(valid&front&~fitting)
        # Base colour per material as photographed: median of its visible texels in the registered photo.
        source=photos[plan['sourceId']]
        photographed=np.stack([map_coordinates(source[:,:,k],[canvas_xy[:,:,1],canvas_xy[:,:,0]],order=1,mode='constant',cval=0) for k in range(3)],-1)
        for i in range(len(samples)):
            region=(assign==i)&(weight>.5)
            if region.sum()>=256:
                material_mean[assign==i]=np.median(photographed[region],axis=0)
                detail[assign==i]/=np.maximum(np.median(detail[region],axis=0),.2)   # see material_synthesis
        colors=colors*(1-weight[:,:,None])+np.clip(material_mean*detail,0,1)*weight[:,:,None]
        relief=np.where(fabric_mask>0,PHOTO_RELIEF['fabric'],PHOTO_RELIEF['other'])
        height=np.log(np.maximum(detail@np.array([.2126,.7152,.0722]),1e-3))*relief*weight
        dy,dx=np.gradient(height);inner=distance_transform_edt(valid)>=2
        n=normalmap*2-1;n[:,:,0]-=dx*inner;n[:,:,1]+=dy*inner
        normalmap=np.where(valid[:,:,None],n/np.maximum(np.linalg.norm(n,axis=2,keepdims=True),1e-8)*.5+.5,normalmap)
        photo_detail_report=dict(mode=DETAIL_MODE,sourceId=plan['sourceId'],texels=int(np.sum(weight>0)))
        evidence['geometry']['photoDetail']=photo_detail_report
    if detail_material:
        from surface_detail import write_detail
        evidence['detailMaterial']=write_detail(out,plan,fabric_mask,material_patches)
        evidence['geometry']['colorSampling']='low-frequency-separated-nonperiodic-translations-no-grain-rotation'
    for name,data in [('base-color',colors),('normal',normalmap),('roughness',roughness),('metallic',metallic)]:
        nearest=distance_transform_edt(~valid,return_distances=False,return_indices=True);data[~valid]=data[nearest[0][~valid],nearest[1][~valid]]
        Image.fromarray(np.uint8(np.rint(np.clip(data[::-1],0,1)*255))).save(out/(name+'.png'))
    synth=dict(mode=MODE,plan=plan,regions=counts,photoRgbProjected=False,materialAssignment='verified-region-and-local-detail',observedMaterialTexels=int(observed.sum()),inferredMaterialTexels=int(np.sum(valid&~observed)))
    return v,f,np.column_stack([uv[:,0],1-uv[:,1]]),synth
