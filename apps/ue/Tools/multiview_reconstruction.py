"""Product photos -> TRELLIS.2 shape -> photographed surface (ADR-043). No SKU paths."""
from pathlib import Path
import sys,json,hashlib,time
from reconstruction_recipe import atomic_json,collision_parts,clean_surface
from comfy_runtime import MODELS,COMFY_REV
from shape_generation import GENERATOR
MANIFEST_VERSION=13

# ADR-041: off. Moving generated vertices onto planes squared Porto's rims but crumpled SALA's drawer front and erased
# or roughened its gaps (jagged faces 62 -> 300+); it did not converge to the quality bar. Kept for the redesign.
SHAPE_SQUARING=False
SOFT_KINDS=('fabric','leather')

def finish_surface(v,f,dims,inputs,out,single,status=lambda text:None,source=None,texture_photos=None,material_plan=None,side_photos=None,resolution=1024,relief=None):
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
    to_fitted=lambda p:(np.asarray(p)@np.asarray(alignment['rotation'],np.float64)-origin)*scale
    field=dict(relief[2],points=to_fitted(relief[2]['points'])) if relief is not None else None
    status('写真の形状と素材の領域を照合し、素材テクスチャを適用しています' if material_plan else '写真の撮影角度と遠近を調べ、面ごとに色と表面を再構成しています')
    textured,f,uv,appearance=bake(v,f,inputs,out,resolution=resolution,single_view=single,alignment=alignment,dimensions=dims,projection_vertices=fitted,fit_mesh=fit_mesh,texture_photos=texture_photos,material_plan=material_plan,side_photos=side_photos if material_plan else None,register=relief is not None,field=field,high=(to_fitted(relief[0]),relief[1]) if relief is not None else None)
    v,f,uv,colors,removed=clean_surface(textured,f,uv,np.ones(textured.shape))
    if relief is not None:
        status('元の形の細かい凹凸を、表面の画像に移しています')
        appearance['shapeNormals']=bake_shape_normals(v,f,uv,to_fitted(relief[0]),relief[1],out)
        from glass_surface import glass_faces
        appearance['_glass'],appearance['glass']=glass_faces(v,f,field)
    return v,f,uv,colors,removed,alignment,appearance

def bake_shape_normals(v,f,uv,high_v,high_f,out):
    """Puts the generator's full-resolution relief under the material's fine grain in normal.png."""
    import numpy as np
    from PIL import Image
    import surface_normals
    path=Path(out)/'normal.png'
    with Image.open(path) as image:grain=np.asarray(image.convert('RGB'),np.float32)/255
    relief,report=surface_normals.bake(v,f,uv,high_v,high_f,grain.shape[0])
    Image.fromarray(np.uint8(np.clip(relief,0,1)*255)).save(Path(out)/'shape-normal.png')
    Image.fromarray(np.uint8(np.clip(surface_normals.combine(relief,grain),0,1)*255)).save(path)
    return report

def owned_photo_progress(photos,chosen):
    usable=sum(bool(row.get('eligible')) for row in photos)
    return f'登録写真{len(photos)}枚を確認。形は写真1枚から作り、角度が合った写真（最大{max(0,usable-1)}枚）は表面にも使います。'

def reconstruct(job,profile,out,status):
    from multiview_photos import collect
    from multiview_cache import reuse,remember
    all_photos,chosen=collect(job,profile,out,status)
    if job['source']['productId'].startswith('own-'):
        original_status=status
        coverage=owned_photo_progress(all_photos,chosen)
        def status(message,state='running'):
            original_status(coverage+' '+message,state)
        original_status(coverage)
    keys=profile.get('_cacheKeys')
    if keys and reuse(profile['_cacheRoot'],keys['generation'],profile.get('_modelRoot'),job,out,chosen):
        return True
    generate(job,profile,out,status,all_photos,chosen)
    if keys:remember(profile['_cacheRoot'],keys,all_photos,out)
    return False

def generate(job,profile,out,status,all_photos,chosen):
    stage_started=time.perf_counter();timings={}
    def timed(name,fn,*args,**kwargs):
        before=time.perf_counter();result=fn(*args,**kwargs);timings[name]=time.perf_counter()-before
        atomic_json(out/'shape-timings.json',timings)
        return result
    import numpy as np
    from PIL import Image,ImageOps
    sys.path.insert(0,profile['triposrPackages']);sys.path.insert(0,profile['simplificationPackages'])
    from photo_preparation import cutout,normalized_foreground
    import segmentation,shape_generation
    from dimension_fit import component_height_evidence
    row=chosen['front']
    from material_synthesis import prepare
    if not (out/'material-plan.json').exists():timed('material',prepare,job,profile,out,row,status)
    with Image.open(out/row['file']) as image:rgba,_=cutout(ImageOps.exif_transpose(image).convert('RGB'),profile,row.get('cutBox'))
    segmentation.release()
    prepared,_=normalized_foreground(rgba,512);name='prepared-'+row['id']+'.png';Image.fromarray(np.uint8(prepared*255)).save(out/name)
    inputs=[dict(id=row['id'],url=row['url'],caption=row['caption'],view='front',file=row['file'],sha256=row['sha256'],processedFile=name,
        processedSha256=hashlib.sha256((out/name).read_bytes()).hexdigest(),assessment=row['assessment'])]
    atomic_json(out/'conditioning.json',dict(version=2,inputs=[dict(id=row['id'],sha256=row['sha256'],view='front')],models={role:MODELS[role]['sha256'] for role in ('segmenter','shape','shapeVae','shapeVision','textureVae')}))
    dims=[job['source']['dimensions'][k] for k in ('widthMm','depthMm','heightMm')]
    v,f,high_v,high_f,field,report=timed('shape',shape_generation.generate,rgba,profile,dims,out,status,component_height_evidence(job['source']) is None)
    atomic_json(out/'shape-report.json',report)
    np.savez(out/'raw-shape.npz',vertices=v,faces=f,highVertices=high_v.astype(np.float32),highFaces=high_f.astype(np.int32),fieldPoints=field['points'],fieldValues=np.uint8(np.rint(np.clip(field['values'],0,1)*255)))
    appearance=timed('surface',write_surface,job,out,v,f,inputs,all_photos,status,profile,(high_v,high_f,field),report,row.get('cutBox'))
    if not profile.get('_keepShape'):(out/'raw-shape.npz').unlink()
    atomic_json(out/'generation-statistics.json',dict(seconds=time.perf_counter()-stage_started,timings=timings,shape=report,appearance=appearance))

# ADR-039: every other whole-product photo of the same finish and configuration is texture evidence (never shape
# input). Each is used only through a camera whose silhouette of the generated shape agrees with the photo.
EXTRA_TEXTURE_PHOTOS=4        # used (after the colour and camera checks)
EXTRA_TEXTURE_CANDIDATES=4    # tried (each needs background removal; 10 took Porto 90 s -> 580 s and added none)
def texture_only_photos(all_photos,used):
    taken={p['id'] for p in used}
    def eligible(p):
        a=p.get('assessment') or {}
        return bool(p.get('file') and p['id'] not in taken and all(a.get(k) is True for k in ('same_product','same_finish','same_configuration','whole_object'))
            and p.get('foregroundReview',{}).get('cutEdges',4)<2)
    plain=lambda p:p['foregroundReview'].get('backgroundDeviation',1e9)
    return sorted([p for p in all_photos if eligible(p)],key=plain)[:EXTRA_TEXTURE_CANDIDATES]

def write_surface(job,out,v,f,inputs,all_photos,status,profile,high,shape_report,cut_box=None):
    """Replayable finishing stage: real size, photographed surface, shape relief, manifest."""
    import numpy as np
    from multiview_photos import SINGLE_MODE,SINGLE_WARNING
    single=True;mode=SINGLE_MODE;generator=GENERATOR;model_hash=MODELS['shape']['sha256'];model_revision=MODELS['shape']['revision']
    dims=np.array([job['source']['dimensions'][k] for k in ['widthMm','depthMm','heightMm']])
    from photo_preparation import texture_inputs
    import segmentation
    texture_resolution=2048
    status('掲載写真の元解像度を保ち、表面の模様を準備しています')
    extra_photos=texture_only_photos(all_photos,inputs)
    texture_photos,texture_records=texture_inputs([dict(p,cutBox=cut_box) for p in inputs]+extra_photos,out,profile);segmentation.release()
    side_photos=[dict(p,extraView=True) for p in extra_photos]
    from material_synthesis import prepare
    plan_file=out/'material-plan.json'
    material_plan=json.loads(plan_file.read_text(encoding='utf-8')) if plan_file.exists() else None
    sampling_hash=hashlib.sha256((Path(__file__).parent/'material_synthesis.py').read_bytes()).hexdigest()
    if material_plan is None or material_plan.get('analysis',{}).get('materialSamplingCodeHash')!=sampling_hash:
        material_plan=prepare(job,profile,out,dict(inputs[0],cutBox=cut_box),status)
    v,f,uv,colors,removed,alignment,appearance=finish_surface(v,f,dims,inputs,out,single,status,source=job['source'],texture_photos=texture_photos,material_plan=material_plan,side_photos=side_photos,resolution=texture_resolution,relief=high)
    if texture_records:appearance['texturePhotoInputs']=texture_records
    fit=json.loads((out/'dimension-fit.json').read_text(encoding='utf-8')) if (out/'dimension-fit.json').exists() else None
    if fit:dims=np.array(fit['fittedSizeMm'])
    glass=appearance.pop('_glass',[])
    atomic_json(out/'mesh.json',dict(version=2,units='mm-x-depth-height',vertices=v.round(4).tolist(),triangles=f.reshape(-1).tolist(),uvs=uv.round(7).tolist(),colors=colors.tolist(),**(dict(glass=glass) if glass else {})))
    sha=lambda name:hashlib.sha256((out/name).read_bytes()).hexdigest()
    materials={role:dict(file=name,sha256=sha(name),width=texture_resolution,height=texture_resolution) for role,name in [('baseColor','base-color.png'),('normal','normal.png'),('roughness','roughness.png'),('metallic','metallic.png')]}
    source=job['source'];variant=next(p for p in source['variants'] if p['id']==job['variantId'])
    calibrated=sum(p['accepted'] for p in appearance['cameras'] if not p.get('textureOnly'))
    extra_used=sum(p['accepted'] for p in appearance['cameras'] if p.get('textureOnly'))
    summary=SINGLE_WARNING+' 商品写真から素材の内側を抽出し、素材の模様と写真に写った細部を表面に反映しました。粗さ・金属度・写っていない面は推定です。寸法は掲載値に合わせた試作です。'
    if not any(s['samplePixels'] for s in material_plan['samples']):summary=SINGLE_WARNING+' 写真から素材サンプルを確定できず、表面色を推定しています。素材の模様・反射は未確認です。'
    elif any(not s['samplePixels'] for s in material_plan['samples']):summary+=' サンプル不足の素材は色からの推定です。'
    if appearance['synthesis']['materialAssignment']=='dominant-material-estimate':summary+=' 素材の部位を確定できず、主素材を適用しています。'
    if fit:summary+=f' 掲載の本体高さ{fit["sourceSizeMm"][2]/10:.1f}cm。生成モデル全高{dims[2]/10:.1f}cmは形状比からの推定です。'
    if glass:summary+=' ガラスの部分は透明にしています。'
    if extra_used:summary+=f' 別角度の写真{extra_used}枚も表面に使いました。'
    # ADR-043: a stage that did not pass is named instead of being presented as finished.
    review=[]
    if not shape_report['matchesPhoto']:review.append('生成した形の輪郭が写真と合っていません')
    if shape_report.get('openingsDiffer'):review.append('細い桟やすき間が写真どおりに再現できていません')
    if not shape_report.get('stands',True):review.append('脚や底の一部が床に届いていません')
    if not shape_report['proportionsAgree'] and not fit:
        # Which listed measure disagrees, and what the photographed shape would give: it may be a partial measure.
        gap=np.asarray(shape_report['proportionLogDifference'],float);k=int(np.argmax(np.abs(gap)));size=[source['dimensions'][n] for n in ('widthMm','depthMm','heightMm')][k]
        review.append(f'掲載の{"幅奥高"[k]}{"" if k==0 else ("行" if k==1 else "さ")}{size/10:.1f}cmに対し、写真から作った形の比では約{size*np.exp(gap[k])/10:.1f}cmです（形は掲載寸法に合わせて伸縮しています）')
    if shape_report['attempts'][shape_report['chosenAttempt']]['mesh']['openEdges']:review.append('形に穴が残っています')
    if not calibrated:review.append('写真の撮影角度を確定できず、模様の位置は推定です')
    if review:summary='【下書き】'+'。'.join(review)+'。 '+summary
    assert '写真から素材' in summary
    execution=json.loads((out/'photo-analysis-execution.json').read_text(encoding='utf-8'))
    atomic_json(out/'recipe.json',dict(version=1,generator=generator,checkpointHash=model_hash,sourceRevision=COMFY_REV,reconstructionMode=mode,warning=SINGLE_WARNING,
        photoAnalysis=dict(model=execution['model'],revision=execution['revision'],checkpointHash=execution['checkpointHash'],viewStatus='estimated-unless-explicit-gallery-label',execution=execution),
        photos=all_photos,geometryInputIds=[p['id'] for p in inputs],texture=appearance,conditioningHash=sha('conditioning.json'),
        alignment=alignment,sources={name:hashlib.sha256((Path(__file__).parent/name).read_bytes()).hexdigest() for name in ['photo_camera.py','mesh_alignment.py','quantized_photo.py','multiview_photos.py','multiview_reconstruction.py','multiview_texture.py','surface_parts.py','surface_colour.py','photo_registration.py','glass_surface.py','invented_openings.py','comfy_runtime.py','segmentation.py','shape_generation.py','surface_normals.py','mesh_photo_camera.py','material_synthesis.py','multiview_cache.py','texture_baker.py','reconstruction_recipe.py','local-3d-worker.py']}))
    atomic_json(out/'quality.json',dict(version=1,status='unadopted-study',calibrated=False,reconstructionMode=mode,warning=SINGLE_WARNING,dimensions=dict(status='single-source-unverified',fittedSizeMm=dims.tolist(),officialResearch=dict(status='unverified',summary=summary)),review=review,shape=shape_report,
        geometry=dict(generator=generator,inputViews=[p['view'] for p in inputs],vertices=len(v),triangles=len(f),removedSubthresholdTriangles=removed,alignment=alignment),appearance=appearance))
    manifest=dict(format='yohaku-generated-study',version=MANIFEST_VERSION,id=job['assetId'],name=source['name']+' / '+variant['name']+' / 1方向生成（背面・側面は推定）',candidateId=job['candidateId'],source=source,variantId=variant['id'],imageUrl=variant['imageUrl'],imageHash=sha('source-image.bin'),
        meshHash=sha('mesh.json'),checkpointHash=model_hash,generatedAt=time.strftime('%Y-%m-%dT%H:%M:%SZ',time.gmtime()),sizeMm=dims.tolist(),dimensionStatus='single-source-unverified',materialStatus='generated-pbr-estimated',qualityStatus='unadopted-study',
        inferred=['back-and-hidden-surfaces','front-direction','single-image-shape','roughness','metallic-zones','microsurface-normal'],coordinates='mm-x-depth-height-centered-floor',parts=collision_parts(v,f),
        settings=dict(resolution=shape_report['resolution'],seed=job['seed'],meshTargetFaces=shape_report['targetFaces'],collisionLeaves=256,textureResolution=texture_resolution,materialProfile=material_plan['mode']),
        generator=dict(name=generator,sourceRevision=COMFY_REV,checkpointRevision=model_revision),recipeHash=sha('recipe.json'),qualityHash=sha('quality.json'),materials=materials,
        inputs=dict(photos=inputs,geometryInputIds=[p['id'] for p in inputs],materialObservations=appearance['contributions']))
    manifest.update(reconstructionMode=mode,warning=SINGLE_WARNING,materialSynthesis=dict(mode=material_plan['mode'],sourceId=material_plan['sourceId'],sourceSha256=material_plan['sourceSha256'],photoRgbProjected=False))
    manifest['name']+=' / 写真由来の素材生成'+(' / 下書き（要確認）' if review else '')
    if fit:
        manifest.update(dimensionStatus='partial-height-estimated',dimensionFit=fit)
        manifest['name']+=' / 全高推定'
        manifest['inferred'].append('estimated-total-height')
        recipe=json.loads((out/'recipe.json').read_text(encoding='utf-8'));recipe['dimensionFit']=fit;atomic_json(out/'recipe.json',recipe)
        quality=json.loads((out/'quality.json').read_text(encoding='utf-8'));quality['dimensionFit']=fit;quality['dimensions']['status']='partial-height-estimated';atomic_json(out/'quality.json',quality)
        manifest['recipeHash']=sha('recipe.json');manifest['qualityHash']=sha('quality.json')
    atomic_json(out/'manifest.json',manifest)
    return appearance
