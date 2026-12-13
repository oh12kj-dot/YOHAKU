"""Versioned local photo reconstruction recipe used by the native application."""
from pathlib import Path
import hashlib,json,math,sys,time

TRIPOSR_HASH='429e2c6b22a0923967459de24d67f05962b235f79cde6b032aa7ed2ffcd970ee'


def atomic_json(path,value):
    temp=path.with_suffix('.tmp')
    temp.write_text(json.dumps(value,ensure_ascii=False,separators=(',',':'),allow_nan=False),encoding='utf-8')
    # UE Shipping's progress reader briefly denies file replacement on Windows.
    # Keep the old complete JSON visible and retry only transient sharing errors.
    for attempt in range(9):
        try:
            temp.replace(path)
            return
        except PermissionError as error:
            if getattr(error,'winerror',None) not in (5,32,33) or attempt==8:
                raise
            time.sleep(min(.02*2**attempt,.25))


def write_mesh_json(path,vertices,faces,uvs,colors,glass=None,round_vertices=False,round_uvs=False,round_colors=False):
    """The shared mesh.json payload (version 2, mm-x-depth-height) written by every
    reconstruction producer; rounding/glass options preserve each producer's output."""
    import numpy as np
    payload=dict(version=2,units='mm-x-depth-height',
        vertices=(np.asarray(vertices).round(4) if round_vertices else np.asarray(vertices)).tolist(),
        triangles=np.asarray(faces).reshape(-1).tolist(),
        uvs=(np.asarray(uvs).round(7) if round_uvs else np.asarray(uvs)).tolist(),
        colors=(np.asarray(colors).round(6) if round_colors else np.asarray(colors)).tolist())
    if glass:
        payload['glass']=glass
    atomic_json(path,payload)


def collision_parts(vertices,faces,leaves=256):
    import numpy as np
    # Every leaf encloses complete triangles, so the union covers the render mesh.
    centers=vertices[faces].mean(axis=1)
    groups=[np.arange(len(faces))]
    while len(groups)<leaves:
        index=max(range(len(groups)),key=lambda i:len(groups[i]))
        group=groups[index]
        if len(group)<2:break
        axis=int(np.ptp(centers[group],axis=0).argmax())
        order=group[np.argsort(centers[group,axis],kind='stable')]
        split=len(order)//2
        groups[index]=order[:split];groups.append(order[split:])
    low_all=vertices.min(axis=0);high_all=vertices.max(axis=0)
    parts=[]
    for group in groups:
        points=vertices[faces[group].reshape(-1)]
        low=np.maximum(points.min(axis=0)-.01,low_all)
        high=np.minimum(points.max(axis=0)+.01,high_all)
        parts.append({'center':((low+high)/2).round(4).tolist(),'size':(high-low).round(4).tolist()})
    return parts


def clean_surface(vertices,faces,uv,colors):
    import numpy as np
    # Apply the same coordinate precision and nonzero-area threshold as the native reader.
    vertices=np.asarray(vertices).round(4)
    a,b,c=vertices[faces[:,0]],vertices[faces[:,1]],vertices[faces[:,2]]
    areas=np.linalg.norm(np.cross(b-a,c-a),axis=1)
    valid=areas>1e-6
    removed=int((~valid).sum())
    faces=faces[valid]
    assert len(faces)>=100, 'insufficient nondegenerate surface'
    used,inverse=np.unique(faces.reshape(-1),return_inverse=True)
    return vertices[used],inverse.reshape((-1,3)),uv[used],colors[used],removed


def reconstruct(job,profile,out,status):
    from official_research import research
    selected=next(v for v in job['source']['variants'] if v['id']==job['variantId'])
    status('公式資料と掲載寸法・素材を比較しています')
    official=research(job['source'],selected['name'])
    from triposr_runtime import configure_runtime
    configure_runtime(profile['triposrRoot'],profile['triposrPackages'],str(Path(profile['triposrModelRoot'])/'dino/config.json'))
    sys.path.insert(0,profile['simplificationPackages'])
    import os
    os.environ['U2NET_HOME']=profile['segmentationModelRoot']
    import numpy as np
    import torch,rembg,trimesh
    from PIL import Image,ImageOps
    from tsr.system import TSR
    from tsr.utils import resize_foreground
    from texture_baker import bake_maps
    started=time.perf_counter();torch.set_num_threads(4);torch.manual_seed(int(job['seed']))
    checkpoint=Path(profile['triposrModelRoot'])/'model.ckpt'
    status('ローカル生成モデルを確認しています')
    assert hashlib.file_digest(checkpoint.open('rb'),'sha256').hexdigest()==TRIPOSR_HASH
    source=job['source'];variant=next(v for v in source['variants'] if v['id']==job['variantId'])
    dimensions=np.array([source['dimensions'][key] for key in ['widthMm','depthMm','heightMm']],np.float64)
    assert np.isfinite(dimensions).all() and ((dimensions>0)&(dimensions<=30000)).all()
    Image.MAX_IMAGE_PIXELS=16000000
    with Image.open(out/'source-image.bin') as image:
        assert image.width*image.height<=16000000
        photo=ImageOps.exif_transpose(image).convert('RGB')
    status('商品を背景から切り出しています')
    session=rembg.new_session('u2netp',providers=['CPUExecutionProvider'])
    cutout=rembg.remove(photo,session=session)
    alpha=np.array(cutout)[:,:,3]
    assert .01 < np.mean(alpha>127) < .98
    cutout.save(out/'foreground.png')
    rgba=np.asarray(resize_foreground(cutout,.85)).astype(np.float32)/255
    prepared=Image.fromarray((255*(rgba[:,:,:3]*rgba[:,:,3:4]+.5*(1-rgba[:,:,3:4]))).astype(np.uint8))
    status('写真から形と色を生成しています')
    model=TSR.from_pretrained(profile['triposrModelRoot'],'config.yaml','model.ckpt')
    model.renderer.set_chunk_size(8192);model.to('cuda');model.eval()
    resolution=192;texture_resolution=2048
    with torch.inference_mode():
        code=model([prepared],device='cuda')[0]
        mesh=model.extract_mesh(code[None],False,resolution=resolution)[0]
        if len(mesh.faces)>50000:
            import fast_simplification
            vertices,faces=fast_simplification.simplify(np.asarray(mesh.vertices),np.asarray(mesh.faces),target_count=50000)
            mesh=trimesh.Trimesh(vertices=vertices,faces=faces,process=False)
        mesh.fix_normals(multibody=True)
        assert 100<=len(mesh.vertices)<=150000 and 100<=len(mesh.faces)<=50000
        status('この家具専用の色と表面を作成しています')
        material_profile='fabric-metal' if official.get('materials',{}).get('upholstery')=='polyester' and official.get('materials',{}).get('frame')=='iron' else 'estimated'
        raw,faces,uv,colors,baking=bake_maps(model,code,mesh,out,texture_resolution,material_profile,int(job['seed']))
    peak=int(torch.cuda.max_memory_allocated());del model,code;torch.cuda.empty_cache()
    low,high=raw.min(axis=0),raw.max(axis=0);assert ((high-low)>.01).all()
    origin=np.array([(low[0]+high[0])/2,(low[1]+high[1])/2,low[2]])
    vertices=(raw-origin)*(dimensions/(high-low))
    vertices,faces,uv,colors,removed_faces=clean_surface(vertices,faces,uv,colors)
    assert (abs(np.ptp(vertices,axis=0)-dimensions)<=.02).all(), 'surface cleanup changed fitted bounds'
    status('寸法・形状・素材のデータを検査しています')
    parts=collision_parts(vertices,faces)
    write_mesh_json(out/'mesh.json',vertices,faces,uv,colors,round_vertices=True,round_uvs=True,round_colors=True)
    materials={}
    for role,file in [('baseColor','base-color.png'),('normal','normal.png'),('roughness','roughness.png'),('metallic','metallic.png')]:
        with Image.open(out/file) as image:assert image.size==(texture_resolution,texture_resolution)
        materials[role]={'file':file,'sha256':hashlib.sha256((out/file).read_bytes()).hexdigest(),'width':texture_resolution,'height':texture_resolution}
    own_files=['reconstruction_recipe.py','triposr_runtime.py','texture_baker.py','local-3d-worker.py','official_research.py']
    recipe={'version':1,'generator':'TripoSR','sourceRevision':'107cefdc244c39106fa830359024f6a2f1c78871','checkpointHash':TRIPOSR_HASH,'sources':{name:hashlib.sha256((Path(__file__).parent/name).read_bytes()).hexdigest() for name in own_files},'isosurface':'skimage-coordinate-adapter-v1','baking':baking,'python':sys.version}
    atomic_json(out/'recipe.json',recipe)
    quality={'version':1,'status':'unadopted-study','profile':'reconstruction-inspection-v2','calibrated':False,'dimensions':{'status':'single-source-unverified','fittedSizeMm':dimensions.tolist(),'officialResearch':official},'geometry':{'vertices':len(vertices),'triangles':len(faces),'collisionLeaves':len(parts),'coarseContainsRender':True,'removedSubthresholdTriangles':removed_faces},'appearance':baking,'checks':[{'gate':'M1','status':'pass','meaning':'render bounds fit published dimensions; not physical verification'},{'gate':'M2','status':'pending','meaning':'major parts require reference comparison'},{'gate':'M3','status':'pending','meaning':'multiple source views required'},{'gate':'M4','status':'pending','meaning':'photo-conditioned color and inferred PBR need reference review'},{'gate':'M5','status':'pending','meaning':'triangle and texture budgets checked; measured runtime acceptance must be linked separately'},{'gate':'M6','status':'pass','meaning':'same-coordinate complete-triangle enclosure'}]}
    atomic_json(out/'quality.json',quality)
    manifest={'format':'yohaku-generated-study','version':2,'id':job['assetId'],'name':source['name']+' / '+variant['name'],'candidateId':job['candidateId'],'source':source,'variantId':variant['id'],'imageUrl':variant['imageUrl'],'imageHash':hashlib.sha256((out/'source-image.bin').read_bytes()).hexdigest(),'meshHash':hashlib.sha256((out/'mesh.json').read_bytes()).hexdigest(),'checkpointHash':TRIPOSR_HASH,'generatedAt':time.strftime('%Y-%m-%dT%H:%M:%SZ',time.gmtime()),'sizeMm':dimensions.tolist(),'dimensionStatus':'single-source-unverified','materialStatus':'generated-pbr-estimated','qualityStatus':'unadopted-study','inferred':['back-and-hidden-surfaces','front-direction','single-image-shape','roughness','metallic-zones','microsurface-normal'],'coordinates':'mm-x-depth-height-centered-floor','parts':parts,'settings':{'resolution':resolution,'seed':int(job['seed']),'meshTargetFaces':50000,'collisionLeaves':256,'textureResolution':texture_resolution,'materialProfile':material_profile},'generator':{'name':'TripoSR','sourceRevision':'107cefdc244c39106fa830359024f6a2f1c78871','checkpointRevision':'5b521936b01fbe1890f6f9baed0254ab6351c04a'},'recipeHash':hashlib.sha256((out/'recipe.json').read_bytes()).hexdigest(),'qualityHash':hashlib.sha256((out/'quality.json').read_bytes()).hexdigest(),'materials':materials}
    atomic_json(out/'manifest.json',manifest)
    atomic_json(out/'generation-statistics.json',{'seconds':time.perf_counter()-started,'peakVramBytes':peak,'vertices':len(vertices),'triangles':len(faces),'textureResolution':texture_resolution})
