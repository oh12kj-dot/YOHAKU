"""Fresh reconstruction using exact-photo-bound reviewed recipes.

No product-ID geometry branch. Other photographs use the ordinary inference
path. Historical conditioning in a reviewed bundle is a comparison record only.
"""
from pathlib import Path
import copy,json,hashlib,shutil,time
from reconstruction_recipe import atomic_json,collision_parts,clean_surface

def sha(path):
    with Path(path).open('rb') as stream:return hashlib.file_digest(stream,'sha256').hexdigest()
def read(path):return json.loads(Path(path).read_text(encoding='utf-8-sig'))

def prepare_reviewed(job,out,status):
    """Re-download required evidence before bypassing repeated VLM association."""
    index=Path(__file__).parent/'ReviewedReconstructions/index.json'
    if not index.exists():return None
    from multiview_photos import download
    variant=next(v for v in job['source']['variants'] if v['id']==job['variantId']);gallery={p['id']:p for p in variant['images']};dims=job['source']['dimensions']
    for entry in read(index)['entries']:
        template=Path(__file__).parent/'ReviewedModels'/entry['templateId'];m=read(template/'manifest.json')
        if m['variantId']!=job['variantId'] or m['imageUrl']!=variant['imageUrl'] or m['sizeMm']!=[dims['widthMm'],dims['depthMm'],dims['heightMm']]:continue
        if sha(template/'manifest.json')!=entry['manifestHash']:raise ValueError('Reviewed model manifest changed')
        e=read(template/'recipe.json')['texture']['synthesis']['plan']['analysis']['surfaceEvidence'];required={s['id']:s['sha256'] for s in e['sources']};required.update({s['id']:s['sha256'] for s in m['inputs']['photos']})
        if any(i not in gallery for i in required):continue
        status('部品レシピの出典写真を取得し、内容が一致するか照合しています')
        photos=[]
        for ident,expected in required.items():
            row=dict(gallery[ident],file='input-'+ident+'.bin');row['sha256']=download(row['url'],Path(out)/row['file'],job['source']['productId'])
            photos.append(row)
        bound=match(job,photos)
        if bound:
            atomic_json(Path(out)/'photo-selection.json',dict(version=1,photos=photos,assessmentBasis='exact-byte-match-to-agent-reviewed-photo-evidence'))
            return photos,bound
    return None

def match(job,photos,root=None):
    root=Path(root) if root else Path(__file__).parent/'ReviewedReconstructions'
    if not (root/'index.json').is_file():return None
    current={p['id']:p for p in photos if p.get('file')};dims=job['source']['dimensions']
    for entry in read(root/'index.json')['entries']:
        # Asset directories and recipe filenames are deliberately unparameterized.
        ident=entry['templateId']
        import re
        if not re.fullmatch(r'study-mv-[0-9a-f]{32}',ident):raise ValueError('Invalid reviewed template ID')
        template=Path(__file__).parent/'ReviewedModels'/ident;m=read(template/'manifest.json')
        if sha(template/'manifest.json')!=entry['manifestHash']:raise ValueError('Reviewed template changed')
        variant=next(v for v in job['source']['variants'] if v['id']==job['variantId'])
        if m['variantId']!=job['variantId'] or variant['imageUrl']!=m['imageUrl'] or m['sizeMm']!=[dims['widthMm'],dims['depthMm'],dims['heightMm']]:continue
        evidence=read(template/'recipe.json')['texture']['synthesis']['plan']['analysis']['surfaceEvidence']
        required={s['id']:s['sha256'] for s in evidence['sources']}
        required.update({p['id']:p['sha256'] for p in m['inputs']['photos']})
        if any(i not in current or current[i]['sha256']!=h for i,h in required.items()):continue
        path=root/(ident+'.json')
        if sha(path)!=entry['recipeHash']:raise ValueError('Reviewed reconstruction recipe changed')
        return template,read(path),entry
    return None

def reconstruct(job,profile,out,status,photos,bound,material_study=None):
    import sys
    for key in ['triposrPackages','simplificationPackages']:sys.path.insert(0,profile[key])
    import numpy as np
    from PIL import Image,ImageOps
    from upholstery_reconstruction import validate_recipe,build_part_graph
    from evidenced_surface import refine_geometry,bake_materials
    from photo_preparation import texture_inputs
    from photo_camera import fit,to_world
    from multiview_texture import CAMERAS
    started=time.perf_counter();out=Path(out);template,graph,entry=bound
    for p in photos:
        if p.get('file') and sha(out/p['file'])!=p['sha256']:raise ValueError('Current photo bytes changed')
    # Only immutable model payload; preserve the current job and downloaded photos.
    for p in template.iterdir():
        if p.is_file() and not p.name.startswith('input-'):shutil.copyfile(p,out/p.name)
    m=read(template/'manifest.json');recipe=read(template/'recipe.json');quality=read(template/'quality.json')
    plan=copy.deepcopy(recipe['texture']['synthesis']['plan']);e=plan['analysis']['surfaceEvidence']
    e['materialPatches']=copy.deepcopy(graph.get('materialPatches',[]))
    validate_recipe(graph,{p['id']:p['sha256'] for p in photos if p.get('file')})
    for i,s in enumerate(plan['samples']):
        if s['kind']=='fabric':shutil.copyfile(out/'generated-material-tile.png',out/f'evidence-tile-{i}.png')
        else:Image.new('RGB',(256,256),tuple(round(c*255) for c in s['meanRgb'])).save(out/f'evidence-tile-{i}.png')
    fresh_material=material_study is None and profile.get('generateReviewedMaterial',True)
    if fresh_material or material_study is not None:
        from local_material_generation import generate
        from generated_material import apply_generated
        close=e['closeupMaterial'];source=next(s for s in e['sources'] if s['id']==close['sourceId'])
        study=generate(out,profile,out/source['file'],close['roiPixels'],job['seed'],status) if fresh_material else Path(material_study)
        apply_generated(study,out,plan,plan['samples'][0]['tileScaleMm'])
    status('確認済みの部品形状、縫製、独立した微細素材を再構成しています')
    v,f,ids,report=build_part_graph(graph)
    binding={r['id']:r['sampleIndex'] for r in e['regions']};face_samples=np.array([binding[p['materialRegionId']] for p in graph['parts']],np.int32)[ids]
    atomic_json(out/'upholstery-recipe.json',graph);graph_hash=sha(out/'upholstery-recipe.json')
    e['geometry'].update(partRecipe=graph,partRecipeHash=graph_hash,partReconstruction=report,initialShape='reviewed-part-reconstruction-no-new-hunyuan-inference',finalGeometry='reviewed-parametric-part-reconstruction',comparisonBaselineGenerator=m['generator'])
    images,records=texture_inputs(m['inputs']['photos'],out,profile);cameras=[]
    for row in m['inputs']['photos']:
        forward,right=map(np.asarray,CAMERAS[row['view']]);local=np.column_stack([v@right,v@forward,v[:,2]])
        camera=fit(images[row['id']],np.ptp(local,axis=0),{},local,f)
        if camera['accepted']:camera['camera']=to_world(camera['camera'],forward,right)
        cameras.append(dict(id=row['id'],view=row['view'],**camera))
    atomic_json(out/'camera-fit-diagnostics.json',cameras)
    v,f,body,colors=refine_geometry(v,f,plan,out,records,cameras)
    v,f,uv,synth=bake_materials(v,f,plan,out,records,cameras,body,colors,resolution=2048,face_samples=face_samples,surface_parts=(graph,ids,report),detail_material=True,photos=images)
    for d in e['details']:
        if d.get('meshFaceRange'):
            lo,hi=d['meshFaceRange'];vertices=f[lo:hi].reshape(-1);d['meshVertexRange']=[int(vertices.min()),int(vertices.max()+1)]
    v,f,uv,colors,removed=clean_surface(v,f,uv,np.ones(v.shape))
    if removed:raise ValueError('Degenerate reconstructed faces')
    atomic_json(out/'mesh.json',dict(version=2,units='mm-x-depth-height',vertices=v.tolist(),triangles=f.reshape(-1).tolist(),uvs=uv.tolist(),colors=colors.tolist()))
    atomic_json(out/'material-plan.json',plan)
    appearance=dict(recipe['texture'],cameras=cameras,synthesis=synth)
    operator_hash=sha(Path(__file__).with_name('upholstery_reconstruction.py'))
    recipe.update(texture=appearance,sourceRevision=operator_hash,geometryRecipeHash=graph_hash)
    for name in ['reviewed_reconstruction.py','surface_detail.py','upholstery_reconstruction.py','evidenced_surface.py','local_material_generation.py','local_material_client.py']:recipe['sources'][name]=sha(Path(__file__).with_name(name))
    quality['appearance']=appearance;quality['geometry'].update(vertices=len(v),triangles=len(f))
    quality['dimensions']['officialResearch']['summary']='写真から素材を生成し、写真を確認した部品を再構成しています。局所変形・可変縫製と、色から独立した微細法線・粗さを使用。厚み・凹凸・反射・素材尺度は推定で、実物相当の外観は未合格です。'
    atomic_json(out/'recipe.json',recipe);atomic_json(out/'quality.json',quality)
    m.update(version=12,id=job['assetId'],source=job['source'],variantId=job['variantId'],candidateId=job['candidateId'],generatedAt=time.strftime('%Y-%m-%dT%H:%M:%SZ',time.gmtime()),name=job['source']['name']+' / 写真由来の素材生成 / 局所形状・縫製・詳細素材 v12',meshHash=sha(out/'mesh.json'),recipeHash=sha(out/'recipe.json'),qualityHash=sha(out/'quality.json'),geometryRecipeHash=graph_hash,parts=collision_parts(v,f))
    m['generator']['sourceRevision']=operator_hash;m['settings']['seed']=job['seed']
    for item in m['materials'].values():item['sha256']=sha(out/item['file'])
    atomic_json(out/'manifest.json',m)
    atomic_json(out/'reviewed-reconstruction-run.json',dict(seconds=time.perf_counter()-started,templateId=entry['templateId'],templateManifestHash=entry['manifestHash'],freshGeometry=True,freshMaterial=fresh_material,retainedMaterialInference=material_study is not None,historicalConditioning='comparison-record-only',vertices=len(v),triangles=len(f)))
