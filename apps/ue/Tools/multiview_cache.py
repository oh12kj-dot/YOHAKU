"""Content-addressed local reuse; current photograph bytes are checked first."""
from pathlib import Path
import hashlib,json,re,shutil,uuid,importlib.metadata,subprocess

def digest(path):
    with Path(path).open('rb') as stream:return hashlib.file_digest(stream,'sha256').hexdigest()

def canonical(value):return json.dumps(value,ensure_ascii=False,sort_keys=True,separators=(',',':'),allow_nan=False).encode('utf-8')
def key(value):return hashlib.sha256(canonical(value)).hexdigest()
def source_context(source):return {k:v for k,v in source.items() if k!='retrievedAt'}

def context(job,profile,photos):
    here=Path(__file__).parent;model=Path(profile['photoAnalysisModelRoot'])
    configs={p.name:digest(p) for p in model.glob('*.json')}
    versions={}
    for name in ['torch','transformers','Pillow','numpy','rembg','trimesh','xatlas','fast-simplification']:
        try:versions[name]=importlib.metadata.version(name)
        except importlib.metadata.PackageNotFoundError:versions[name]='missing'
    if profile.get('photoAnalysisBackend')=='llama.cpp':
        from quantized_photo import identity
        analyzer=identity(profile)
    else:analyzer=dict(checkpoint=digest(model/'model.safetensors'),configs=configs)
    analysis=key(dict(source=source_context(job['source']),variant=job['variantId'],photos=[{k:p.get(k) for k in ['id','url','caption','sha256','reason']} for p in photos],
        analyzer=analyzer,segmentation=digest(Path(profile['segmentationModelRoot'])/'u2netp.onnx'),
        code=digest(here/'multiview_photos.py'),cacheCode=digest(__file__),versions=versions))
    generation=key(dict(analysis=analysis,candidate=job['candidateId'],seed=job['seed'],checkpoint=digest(profile['multiviewCheckpoint']),
        reviewedCode={n:digest(here/n) for n in ['reviewed_reconstruction.py','surface_detail.py','upholstery_reconstruction.py','evidenced_surface.py','local_material_generation.py','local_material_client.py','owned_process_group.py','multiview_texture.py','material_synthesis.py']},
        shapeQualityMode=profile.get('shapeQualityMode','baseline'),qualityCheckpoint=digest(profile['qualityShapeCheckpoint']) if profile.get('shapeQualityMode')=='compare-single-view' and profile.get('qualityShapeCheckpoint') and Path(profile['qualityShapeCheckpoint']).is_file() else None,
        comfyRevision=subprocess.check_output(['git','-C',profile['comfyRoot'],'rev-parse','HEAD'],text=True).strip(),
        code={name:digest(here/name) for name in ['material_synthesis.py','shape_quality.py','photo_preparation.py','mesh_photo_camera.py','dimension_fit.py','photo_camera.py','mesh_alignment.py','multiview_reconstruction.py','multiview_texture.py','surface_parts.py','texture_baker.py','reconstruction_recipe.py','local-3d-worker.py']},versions=versions))
    return dict(analysis=analysis,generation=generation)

def write(root,kind,cache_key,payload):
    root=Path(root)/kind;root.mkdir(parents=True,exist_ok=True)
    path=root/(cache_key+'.json');temp=root/(cache_key+'.'+uuid.uuid4().hex+'.tmp')
    try:
        temp.write_bytes(canonical(dict(version=1,key=cache_key,payload=payload,sha256=key(payload))))
        temp.replace(path)
    finally:
        if temp.exists():temp.unlink()

def read(root,kind,cache_key):
    try:
        path=Path(root)/kind/(cache_key+'.json')
        if path.stat().st_size>1024*1024:return None
        record=json.loads(path.read_text(encoding='utf-8'))
        if record.get('version')!=1 or record.get('key')!=cache_key or record.get('sha256')!=key(record['payload']):return None
        return record['payload']
    except (OSError,ValueError,KeyError,TypeError):return None

def eligible(assessment):
    return isinstance(assessment,dict) and all(assessment.get(k) is True for k in ['same_product','same_finish','same_configuration','whole_object']) and assessment.get('view') in ['front','left','back','right'] and type(assessment.get('confidence')) in (int,float) and .9<=assessment['confidence']<=1

def load_analysis(root,cache_key,current):
    payload=read(root,'analysis',cache_key)
    if not isinstance(payload,dict) or not isinstance(payload.get('photos'),list) or len(payload['photos'])!=len(current):return None
    merged=[]
    for old,new in zip(payload['photos'],current):
        if not isinstance(old,dict) or any(old.get(k)!=new.get(k) for k in ['id','url','caption','sha256']):return None
        if type(old.get('eligible')) is not bool or not isinstance(old.get('reason'),str):return None
        if old['eligible'] and (new['reason'] or old['reason'] or not eligible(old.get('assessment'))):return None
        if not old['eligible'] and not old['reason']:return None
        row=dict(new)
        for name in ['reason','eligible','assessment','foregroundReview']:
            if name in old:row[name]=old[name]
        merged.append(row)
    usable=[p for p in merged if p['eligible']]
    if not usable or not any(p['assessment']['view']=='front' for p in usable):return None
    if len({p['sha256'] for p in usable})!=len(usable):return None
    return merged

def result_files(manifest):
    result={'manifest.json':None,'mesh.json':manifest['meshHash'],'source-image.bin':manifest['imageHash'],'recipe.json':manifest['recipeHash'],'quality.json':manifest['qualityHash']}
    for texture in manifest['materials'].values():result[texture['file']]=texture['sha256']
    for photo in manifest['inputs']['photos']:
        result[photo['file']]=photo['sha256'];result[photo['processedFile']]=photo['processedSha256']
    return result

def reuse(root,cache_key,model_root,job,out,chosen):
    record=read(root,'results',cache_key)
    if not isinstance(record,dict) or not model_root or not re.fullmatch(r'study-mv-[0-9a-f]{32}',str(record.get('id',''))):return False
    folder=Path(model_root)/record['id']
    try:
        if digest(folder/'manifest.json')!=record['manifestHash']:return False
        manifest=json.loads((folder/'manifest.json').read_text(encoding='utf-8'))
        single=len(chosen)==1
        if manifest['version'] not in ((5,6,7,8,9) if single else (4,6,9)) or manifest['id']!=record['id'] or manifest['candidateId']!=job['candidateId'] or manifest['variantId']!=job['variantId'] or source_context(manifest['source'])!=source_context(job['source']):return False
        photos=manifest['inputs']['photos']
        if [(p['view'],p['id'],p['sha256']) for p in photos]!=[(view,p['id'],p['sha256']) for view,p in chosen.items()]:return False
        if len({p['sha256'] for p in photos})<(1 if single else 2) or len({p['view'] for p in photos})<(1 if single else 2) or not all(eligible(p['assessment']) for p in photos):return False
        files=result_files(manifest);recipe=json.loads((folder/'recipe.json').read_text(encoding='utf-8'))
        if single:
            from multiview_photos import SINGLE_MODE,SINGLE_WARNING
            quality=json.loads((folder/'quality.json').read_text(encoding='utf-8'))
            if photos[0]['view']!='front' or any(r.get('reconstructionMode')!=SINGLE_MODE or r.get('warning')!=SINGLE_WARNING for r in [manifest,recipe,quality]):return False
        files['conditioning.json']=recipe['conditioningHash']
        allowed=r'(?:manifest|mesh|recipe|quality|conditioning)\.json|source-image\.bin|(?:base-color|normal|roughness|metallic)\.png|input-[0-9a-f]{32}\.bin|prepared-[0-9a-f]{32}\.png'
        if any(not re.fullmatch(allowed,name) or (name!='manifest.json' and (not isinstance(sha,str) or not re.fullmatch('[0-9a-f]{64}',sha) or digest(folder/name)!=sha)) for name,sha in files.items()):return False
    except (OSError,ValueError,KeyError,TypeError):return False
    # The native publisher independently revalidates the complete immutable asset.
    for name in files:shutil.copyfile(folder/name,Path(out)/name)
    from reconstruction_recipe import atomic_json
    atomic_json(Path(out)/'reuse.json',dict(reused=True,id=record['id'],manifestHash=record['manifestHash']))
    return True

def remember(root,keys,photos,out):
    try:
        manifest=json.loads((Path(out)/'manifest.json').read_text(encoding='utf-8'))
        write(root,'analysis',keys['analysis'],dict(photos=photos))
        write(root,'results',keys['generation'],dict(id=manifest['id'],manifestHash=digest(Path(out)/'manifest.json')))
    except (OSError,ValueError,KeyError,TypeError):pass # Cache failure never invalidates a finished model.
