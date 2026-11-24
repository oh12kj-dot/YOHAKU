"""Actual Hunyuan3D-2mv conditioning and multi-photo texture projection. No SKU paths."""
from pathlib import Path
import sys,json,hashlib,time
from reconstruction_recipe import atomic_json,collision_parts,clean_surface
MV_HASH='d36f5881bcdc56726b73e517cd444c13c60732431622da7268145355c8d38e9c'
MODEL_REV='3a761b539b29fe4ff64714813aa9560fd66f5de0'
COMFY_REV='b5cc8830279eae909a59de030af1e50761c36751'

# ADR-041: off. Moving generated vertices onto planes squared Porto's rims but crumpled SALA's drawer front and erased
# or roughened its gaps (jagged faces 62 -> 300+); it did not converge to the quality bar. Kept for the redesign.
SHAPE_SQUARING=False
SOFT_KINDS=('fabric','leather')
SHAPE_TARGET_FACES=50000

def prepare_shape_mesh(vertices, faces):
    import numpy as np
    import trimesh

    mesh = trimesh.Trimesh(vertices, faces, process=True)
    mesh.update_faces(mesh.unique_faces() & mesh.nondegenerate_faces(height=1e-8))
    mesh.remove_unreferenced_vertices()
    if len(mesh.faces) > SHAPE_TARGET_FACES:
        import fast_simplification

        vertices, faces = fast_simplification.simplify(
            np.asarray(mesh.vertices), np.asarray(mesh.faces), target_count=SHAPE_TARGET_FACES)
        mesh = trimesh.Trimesh(vertices, faces, process=False)
    if not 0 < len(mesh.faces) <= SHAPE_TARGET_FACES:
        raise ValueError(f'表面生成に使えるメッシュに変換できませんでした（{len(mesh.faces)}面）')
    mesh.fix_normals(multibody=True)
    return np.asarray(mesh.vertices), np.asarray(mesh.faces)

def mesh_from_volume(volume, threshold=0.6):
    import numpy as np
    from skimage.measure import marching_cubes

    # Extract only level crossings. Joining adjacent active cells without this
    # check creates internal faces and non-manifold edges that stall UV packing.
    vertices, faces, _, _ = marching_cubes(volume, level=threshold, allow_degenerate=False)
    vertices = vertices.astype(np.float64) * (2 / max(volume.shape)) - 1
    # The volume is Z, Y, X in the model's Y-up frame. The editor is Z-up.
    return prepare_shape_mesh(vertices[:, [2, 0, 1]], np.ascontiguousarray(faces))

def finish_surface(v,f,dims,inputs,out,single,status=lambda text:None,source=None,texture_photos=None,material_plan=None,side_photos=None,resolution=1024):
    import numpy as np
    from mesh_alignment import align
    raw,alignment=align(v,f);atomic_json(out/'alignment.json',alignment)
    low,high=raw.min(0),raw.max(0)
    if source is not None:
        from dimension_fit import fit_dimensions
        dims,dimension_fit=fit_dimensions(source,high-low)
        if dimension_fit:atomic_json(out/'dimension-fit.json',dimension_fit)
    assert ((high-low)>.01).all()
    origin=np.array([(low[0]+high[0])/2,(low[1]+high[1])/2,low[2]])
    scale=np.asarray(dims,np.float64)/(high-low)
    fitted=(raw-origin)*scale
    # Upholstery is soft and rounded in reality: its cushions and shells keep the generated shape (ADR-041: squaring
    # flattened TRON's and PSF's backs and seats by up to 50 mm and TRON's photo no longer matched its outline).
    fit_mesh=None
    soft=[s['kind'] for s in (material_plan or {}).get('samples',[]) if s['kind'] in SOFT_KINDS]
    if SHAPE_SQUARING and not soft:
        # ADR-041: generated meshes round every edge (~1% of the size) and wave their flat faces; Porto's top met its
        # side panel in a wavy, rounded line. Flat faces are flattened and their meeting edges rebuilt sharp, at real
        # size, before photos are projected; the generator's frame follows through the same rigid transform.
        from planar_faces import square_up
        fit_mesh=(fitted.copy(),np.asarray(f).copy())
        fitted,f,squaring=square_up(fitted,f)
        v=(fitted/scale+origin)@np.asarray(alignment['rotation'],np.float64).T
        atomic_json(out/'shape-squaring.json',dict(squaring,applied=True,planes=squaring.get('planes',[])))
    elif SHAPE_SQUARING:atomic_json(out/'shape-squaring.json',dict(applied=False,reason='upholstered-material',kinds=soft))
    from multiview_texture import bake
    status('写真の形状と素材の領域を照合し、素材テクスチャを適用しています' if material_plan else '写真の撮影角度と遠近を調べ、面ごとに色と表面を再構成しています')
    textured,f,uv,appearance=bake(v,f,inputs,out,resolution=resolution,single_view=single,alignment=alignment,dimensions=dims,projection_vertices=fitted,fit_mesh=fit_mesh,texture_photos=texture_photos,material_plan=material_plan,side_photos=side_photos if material_plan else None)
    v,f,uv,colors,removed=clean_surface(textured,f,uv,np.ones(textured.shape))
    return v,f,uv,colors,removed,alignment,appearance

def owned_photo_progress(photos,chosen):
    summary=f'登録写真{len(photos)}枚を確認。形状入力は{len(chosen)}方向です。'
    if len(chosen)>1:
        return summary
    if len(photos)>1:
        if all(row.get('eligible') and row['assessment']['view']=='front' for row in photos):
            return summary+' 同じ正面方向に分類されたため、正面写真を1枚使います。'
        return summary+' 別方向の全体写真を確定できず、正面写真を1枚使います。'
    return summary+' 側面・背面の形状は推定です。'

def reconstruct(job,profile,out,status):
    from reviewed_reconstruction import prepare_reviewed,reconstruct as reconstruct_reviewed
    reviewed=prepare_reviewed(job,out,status)
    if reviewed:
        reconstruct_reviewed(job,profile,out,status,*reviewed)
        return False
    from multiview_photos import collect,SINGLE_WARNING
    from multiview_cache import reuse,remember
    all_photos,chosen=collect(job,profile,out,status)
    from reviewed_reconstruction import match,reconstruct as reconstruct_reviewed
    bound=match(job,all_photos)
    if bound:
        reconstruct_reviewed(job,profile,out,status,all_photos,bound)
        return False
    if job['source']['productId'].startswith('own-'):
        original_status=status
        coverage=owned_photo_progress(all_photos,chosen)
        def status(message,state='running'):
            original_status(coverage+' '+message,state)
        original_status(coverage)
    elif len(chosen)==1:
        original_status=status
        def status(message,state='running'):original_status(SINGLE_WARNING+' '+message,state)
        status('別方向の全体写真を確定できないため、確認済みの正面写真で生成します。')
    keys=profile.get('_cacheKeys')
    if keys and reuse(profile['_cacheRoot'],keys['generation'],profile.get('_modelRoot'),job,out,chosen):
        return True
    generate(job,profile,out,status,all_photos,chosen)
    if keys:remember(profile['_cacheRoot'],keys,all_photos,out)
    return False

def generate(job,profile,out,status,all_photos,chosen):
    stage_started=time.perf_counter();timings={}
    from material_synthesis import prepare
    prepare(job,profile,out,chosen['front'],status)
    def timed(name,fn,*args,**kwargs):
        before=time.perf_counter();result=fn(*args,**kwargs);timings[name]=time.perf_counter()-before
        atomic_json(out/'shape-timings.json',timings)
        return result
    assert len(chosen)>=1 and 'front' in chosen and len({p['sha256'] for p in chosen.values()})==len(chosen)
    from multiview_photos import SINGLE_MODE,SINGLE_WARNING
    single=len(chosen)==1;mode=SINGLE_MODE if single else 'multiview'
    import subprocess
    assert subprocess.check_output(['git','-C',profile['comfyRoot'],'rev-parse','HEAD'],text=True).strip()==COMFY_REV,'Multiview runtime code revision changed; run setup after integration review'
    checkpoint=Path(profile['multiviewCheckpoint'])
    assert hashlib.file_digest(checkpoint.open('rb'),'sha256').hexdigest()==MV_HASH
    sys.path.insert(0,profile['comfyRoot'])
    import torch,os
    total_vram=torch.cuda.get_device_properties(0).total_memory
    default_mode='stream-weights' if os.name=='nt' and profile.get('_modelRoot') and total_vram<=10*1024**3 else 'low-vram'
    memory_mode=profile.get('shapeMemoryMode',default_mode)
    if memory_mode not in ('stream-weights','low-vram'):raise ValueError('形状生成のメモリ設定が不正です。')
    # Comfy's low-vram policy retains a minimum fraction of weights on the GPU.
    # With the native D3D viewport resident on an 8GB WDDM device, that minimum
    # spills into shared RAM. Stream layers explicitly rather than relying on paging.
    sys.argv=['multiview-shape','--novram' if memory_mode=='stream-weights' else '--lowvram','--reserve-vram','2.5','--disable-all-custom-nodes']
    atomic_json(out/'shape-memory-policy.json',dict(mode=memory_mode,totalVramBytes=total_vram))
    import comfy.options
    comfy.options.enable_args_parsing()
    import torch
    import numpy as np
    from PIL import Image,ImageOps
    sys.path.insert(0,profile['triposrPackages']);sys.path.insert(0,profile['simplificationPackages'])
    import rembg
    import os
    os.environ['U2NET_HOME']=profile['segmentationModelRoot']
    from photo_preparation import cutout
    inputs=[];pixels={}
    status(f'{len(chosen)}方向の実写真を複数視点モデルへ準備しています')
    for view,row in chosen.items():
        with Image.open(out/row['file']) as image:rgba,_=cutout(ImageOps.exif_transpose(image).convert('RGB'),profile)
        alpha=np.asarray(rgba)[:,:,3];ys,xs=np.where(alpha>127);assert len(xs)>100
        rgba=rgba.crop((xs.min(),ys.min(),xs.max()+1,ys.max()+1));rgba.thumbnail((435,435))
        canvas=Image.new('RGBA',(512,512),(255,255,255,0));canvas.paste(rgba,((512-rgba.width)//2,(512-rgba.height)//2))
        name='prepared-'+row['id']+'.png';canvas.save(out/name)
        rgb=Image.new('RGB',canvas.size,'white');rgb.paste(canvas,mask=canvas.getchannel('A'))
        pixels[view]=torch.from_numpy(np.asarray(rgb).copy().astype(np.float32)/255).unsqueeze(0)
        inputs.append(dict(id=row['id'],url=row['url'],caption=row['caption'],view=view,file=row['file'],sha256=row['sha256'],processedFile=name,
            processedSha256=hashlib.sha256((out/name).read_bytes()).hexdigest(),assessment=row['assessment']))
    import comfy.sd,comfy.model_management as mm,nodes
    from comfy_extras.nodes_hunyuan3d import Hunyuan3Dv2ConditioningMultiView,EmptyLatentHunyuan3Dv2,VAEDecodeHunyuan3D
    from comfy_extras.nodes_model_advanced import ModelSamplingAuraFlow
    started=time.perf_counter()
    timings['preparation']=started-stage_started
    with torch.inference_mode():
        status('複数視点専用モデルを読み込んでいます')
        loaded=timed('modelLoad',comfy.sd.load_checkpoint_guess_config,str(checkpoint),output_vae=True,output_clip=False,output_clipvision=True)
        model,vision,vae=loaded[0],loaded[3],loaded[2];assert vision is not None and vae is not None
        embeds=timed('conditioning',lambda:{key:nodes.CLIPVisionEncode().encode(vision,value,'center')[0] for key,value in pixels.items()})
        positive,negative=Hunyuan3Dv2ConditioningMultiView.execute(**embeds).result
        assert list(positive[0][0].shape)==[1,1370*len(inputs),1536],'Actual multiview conditioning must contain every view'
        features=[e.last_hidden_state for e in embeds.values()]
        assert all(not torch.allclose(features[i],features[j]) for i in range(len(features)) for j in range(i)),'Distinct photos produced identical image conditioning'
        atomic_json(out/'conditioning.json',dict(version=1,inputs=[dict(id=p['id'],sha256=p['sha256'],view=p['view']) for p in inputs],embeddingShape=list(positive[0][0].shape)))
        latent=EmptyLatentHunyuan3Dv2.execute(3072,1)[0];model=ModelSamplingAuraFlow().patch_aura(model,1.0)[0]
        status(f'{len(inputs)}方向の写真を同時に使って3D形状を生成しています')
        samples=timed('sampling',nodes.KSampler().sample,model,job['seed'],30,5.0,'euler','normal',positive,negative,latent)[0]
        status('写真から生成した形状をメッシュへ変換しています')
        voxel=timed('decode',VAEDecodeHunyuan3D.execute,vae,samples,8000,256)[0]
        v,f=timed('voxelToMesh',mesh_from_volume,voxel.data[0].float().cpu().numpy())
        mm.unload_all_models()
    del loaded,model,vision,vae,embeds,positive,negative,samples,voxel;mm.soft_empty_cache()
    np.savez(out/'raw-multiview-shape.npz',vertices=v,faces=f)
    appearance=timed('surface',write_surface,job,out,v,f,inputs,all_photos,single,status,profile)
    if single:
        from shape_quality import compare_shapes
        appearance=timed('shapeComparison',compare_shapes,job,profile,out,inputs,all_photos,appearance,status)
    atomic_json(out/'generation-statistics.json',dict(seconds=time.perf_counter()-started,inputViews=[p['view'] for p in inputs],appearance=appearance))

# ADR-039: every other whole-product photo of the same finish and configuration is texture evidence (never shape
# input). Each is used only through a camera whose silhouette of the generated shape agrees with the photo.
EXTRA_TEXTURE_PHOTOS=4        # used (after the colour and camera checks)
EXTRA_TEXTURE_CANDIDATES=4    # tried (each needs background removal; 10 took Porto 90 s -> 580 s and added none)
def texture_only_photos(all_photos,used):
    taken={p['id'] for p in used}
    def eligible(p):
        a=p.get('assessment') or {}
        return bool(p.get('file') and p['id'] not in taken and all(a.get(k) is True for k in ('same_product','same_finish','same_configuration','whole_object'))
            and type(a.get('confidence')) in (int,float) and a['confidence']>=.9 and a.get('view') in ('front','back','left','right'))
    return sorted([p for p in all_photos if eligible(p)],key=lambda p:-p['assessment']['confidence'])[:EXTRA_TEXTURE_CANDIDATES]

def write_surface(job,out,v,f,inputs,all_photos,single,status,profile=None,generator='Hunyuan3D-2mv'):
    """Replayable finishing stage, also used to verify retained inference output."""
    import numpy as np
    from multiview_photos import SINGLE_MODE,SINGLE_WARNING
    from multiview_texture import MATERIAL_WARNING
    mode=SINGLE_MODE if single else 'multiview'
    from shape_quality import QUALITY_NAME,QUALITY_HASH,QUALITY_REVISION
    assert generator in ('Hunyuan3D-2mv',QUALITY_NAME)
    quality_model=generator==QUALITY_NAME
    assert not quality_model or single
    model_hash=QUALITY_HASH if quality_model else MV_HASH
    model_revision=QUALITY_REVISION if quality_model else MODEL_REV
    dims=np.array([job['source']['dimensions'][k] for k in ['widthMm','depthMm','heightMm']])
    texture_photos=None;texture_records=None;side_photos=[]
    # ADR-035: photo grain and creases need ~1.2 mm texels; the single-view quality model keeps 1024 (Native).
    texture_resolution=1024 if quality_model else 2048
    if profile:
        from photo_preparation import texture_inputs
        status('掲載写真の元解像度を保ち、表面の模様を準備しています')
        # One recorded studio side profile (ADR-027) adds texture evidence for the sides; never shape input.
        from multiview_photos import SIDE_BASIS
        side_photos=[p for p in all_photos if p.get('assessment',{}).get('viewBasis')==SIDE_BASIS and p.get('file') and p['id'] not in {i['id'] for i in inputs}][:1]
        extra_photos=texture_only_photos(all_photos,inputs+side_photos)
        texture_photos,texture_records=texture_inputs(inputs+side_photos+extra_photos,out,profile)
        side_photos=side_photos+[dict(p,extraView=True) for p in extra_photos]
    material_plan=None
    if profile:
        from material_synthesis import prepare
        plan_file=out/'material-plan.json'
        material_plan=json.loads(plan_file.read_text(encoding='utf-8')) if plan_file.exists() else None
        sampling_hash=hashlib.sha256((Path(__file__).parent/'material_synthesis.py').read_bytes()).hexdigest()
        if material_plan is None or material_plan.get('analysis',{}).get('materialSamplingCodeHash')!=sampling_hash:
            material_plan=prepare(job,profile,out,inputs[0],status)
    v,f,uv,colors,removed,alignment,appearance=finish_surface(v,f,dims,inputs,out,single,status,source=job['source'],texture_photos=texture_photos,material_plan=material_plan,side_photos=side_photos,resolution=texture_resolution)
    if texture_records:appearance['texturePhotoInputs']=texture_records
    fit=json.loads((out/'dimension-fit.json').read_text(encoding='utf-8')) if (out/'dimension-fit.json').exists() else None
    if fit:dims=np.array(fit['fittedSizeMm'])
    atomic_json(out/'mesh.json',dict(version=2,units='mm-x-depth-height',vertices=v.round(4).tolist(),triangles=f.reshape(-1).tolist(),uvs=uv.round(7).tolist(),colors=colors.tolist()))
    sha=lambda name:hashlib.sha256((out/name).read_bytes()).hexdigest()
    materials={role:dict(file=name,sha256=sha(name),width=texture_resolution,height=texture_resolution) for role,name in [('baseColor','base-color.png'),('normal','normal.png'),('roughness','roughness.png'),('metallic','metallic.png')]}
    source=job['source'];variant=next(p for p in source['variants'] if p['id']==job['variantId'])
    summary=f'{len(inputs)}方向の掲載写真を形状入力と表面投影に使用。視点・隠面・反射は推定。寸法と実物の照合前です。'
    if single:summary=SINGLE_WARNING+' 写っていない部分は写真による照合前です。寸法は掲載値に合わせた試作です。'
    calibrated=sum(p['accepted'] for p in appearance['cameras'] if not p.get('textureOnly'))
    summary+=f' 撮影角度と遠近を推定して投影した写真は{calibrated}/{len(inputs)}枚です。'
    if fit:summary+=f' 掲載の本体高さ{fit["sourceSizeMm"][2]/10:.1f}cm。生成モデル全高{dims[2]/10:.1f}cmは形状比からの推定です。'
    if calibrated<len(inputs):summary+=' 残りは撮影姿勢を確定できず固定方向での推定投影です。'
    if appearance.get('fallback'):summary+=' '+MATERIAL_WARNING
    if material_plan:
        summary=(SINGLE_WARNING+' ' if single else '')+'商品写真から素材の内側を抽出し、反復可能な素材テクスチャを生成しました。商品全体の写真は貼り付けていません。粗さ・金属度・微細な凹凸・隠面の素材は推定です。'
        if not any(s['samplePixels'] for s in material_plan['samples']):summary=(SINGLE_WARNING+' ' if single else '')+'写真から素材サンプルを確定できず、表面色を推定しています。素材の模様・反射は未確認です。商品全体の写真は貼り付けていません。'
        elif any(not s['samplePixels'] for s in material_plan['samples']):summary+=' サンプル不足の素材は色からの推定です。'
        if appearance['synthesis']['materialAssignment']=='dominant-material-estimate':summary+=' 素材の部位を確定できず、主素材を適用しています。'
        if fit:summary+=f' 掲載の本体高さ{fit["sourceSizeMm"][2]/10:.1f}cm。生成モデル全高{dims[2]/10:.1f}cmは形状比からの推定です。'
    execution=json.loads((out/'photo-analysis-execution.json').read_text(encoding='utf-8'))
    atomic_json(out/'recipe.json',dict(version=1,generator=generator,checkpointHash=model_hash,sourceRevision=COMFY_REV,reconstructionMode=mode,warning=SINGLE_WARNING if single else '',
        photoAnalysis=dict(model=execution.get('model','Qwen/Qwen3-VL-4B-Instruct-GGUF'),revision=execution.get('revision','1cd86afb9a95c410a6038ab3b40d8b578c892266'),checkpointHash=execution.get('checkpointHash','66358cb18bb6b3b1b6675aa412c7a88ef01d228f481184d13668e5201c730a0a'),viewStatus='estimated-unless-explicit-gallery-label',execution=execution),
        photos=all_photos,geometryInputIds=[p['id'] for p in inputs],texture=appearance,conditioningHash=sha('conditioning.json'),
        alignment=alignment,sources={name:hashlib.sha256((Path(__file__).parent/name).read_bytes()).hexdigest() for name in ['photo_camera.py','mesh_alignment.py','quantized_photo.py','multiview_photos.py','multiview_reconstruction.py','multiview_texture.py','surface_parts.py','planar_faces.py','material_synthesis.py','multiview_cache.py','texture_baker.py','reconstruction_recipe.py','local-3d-worker.py']}))
    atomic_json(out/'quality.json',dict(version=1,status='unadopted-study',calibrated=False,reconstructionMode=mode,warning=SINGLE_WARNING if single else '',dimensions=dict(status='single-source-unverified',fittedSizeMm=dims.tolist(),officialResearch=dict(status='unverified',summary=summary)),
        geometry=dict(generator=generator,inputViews=[p['view'] for p in inputs],vertices=len(v),triangles=len(f),removedSubthresholdTriangles=removed,alignment=alignment),appearance=appearance))
    manifest=dict(format='yohaku-generated-study',version=5 if single else 4,id=job['assetId'],name=source['name']+' / '+variant['name']+(' / 1方向生成（背面・側面は推定）' if single else ' / 複数写真生成'),candidateId=job['candidateId'],source=source,variantId=variant['id'],imageUrl=variant['imageUrl'],imageHash=sha('source-image.bin'),
        meshHash=sha('mesh.json'),checkpointHash=model_hash,generatedAt=time.strftime('%Y-%m-%dT%H:%M:%SZ',time.gmtime()),sizeMm=dims.tolist(),dimensionStatus='single-source-unverified',materialStatus='generated-pbr-estimated',qualityStatus='unadopted-study',
        inferred=['back-and-hidden-surfaces','front-direction','single-image-shape' if single else 'multi-image-shape','roughness','metallic-zones','microsurface-normal'],coordinates='mm-x-depth-height-centered-floor',parts=collision_parts(v,f),
        settings=dict(resolution=256,seed=job['seed'],meshTargetFaces=SHAPE_TARGET_FACES,collisionLeaves=256,textureResolution=texture_resolution,materialProfile='multiview-projection'),
        generator=dict(name=generator,sourceRevision=COMFY_REV,checkpointRevision=model_revision),recipeHash=sha('recipe.json'),qualityHash=sha('quality.json'),materials=materials,
        inputs=dict(photos=inputs,geometryInputIds=[p['id'] for p in inputs],textureContributions=appearance['contributions']))
    if single:manifest.update(reconstructionMode=mode,warning=SINGLE_WARNING)
    if fit:
        manifest.update(version=6,dimensionStatus='partial-height-estimated',dimensionFit=fit,reconstructionMode=mode,warning=SINGLE_WARNING if single else '')
        manifest['name']+=' / 全高推定'
        manifest['inferred'].append('estimated-total-height')
        recipe=json.loads((out/'recipe.json').read_text(encoding='utf-8'));recipe['dimensionFit']=fit;atomic_json(out/'recipe.json',recipe)
        quality=json.loads((out/'quality.json').read_text(encoding='utf-8'));quality['dimensionFit']=fit;quality['dimensions']['status']='partial-height-estimated';atomic_json(out/'quality.json',quality)
        manifest['recipeHash']=sha('recipe.json');manifest['qualityHash']=sha('quality.json')
    if appearance.get('fallback'):
        manifest.update(version=7,appearanceFallback=appearance['fallback'])
        manifest['name']+=' / 表面色推定'
    if quality_model:
        manifest['version']=8;manifest['name']+=' / 形状候補2.1'
    if material_plan:
        manifest.update(version=9,materialSynthesis=dict(mode=material_plan['mode'],sourceId=material_plan['sourceId'],sourceSha256=material_plan['sourceSha256'],photoRgbProjected=False),reconstructionMode=mode,warning=SINGLE_WARNING if single else '')
        manifest['settings']['materialProfile']=material_plan['mode']
        manifest['inputs']['materialObservations']=manifest['inputs'].pop('textureContributions')
        manifest['name']+=' / 写真由来の素材生成'
    atomic_json(out/'manifest.json',manifest)
    return appearance
