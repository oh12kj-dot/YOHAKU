"""Generate a fresh local shape, then reconstruct photo-evidenced materials/fittings.

An opt-in study command: it never modifies user models, layouts or runtime profile.
"""
from pathlib import Path
import sys,json,hashlib,shutil,uuid,time
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'apps/ue/Tools'))
from reconstruction_recipe import atomic_json,collision_parts,clean_surface

if __name__=='__main__':
 source,analysis,refined,out,profile_path=map(Path,sys.argv[1:6]);reuse='--reuse-shape' in sys.argv
 assert not out.exists(),'Study destination must be new'
 profile=json.loads(profile_path.read_text(encoding='utf-8-sig'))
 for key in ['triposrPackages','simplificationPackages']:sys.path.insert(0,profile[key])
 import numpy as np,trimesh
 from evidenced_surface import prepare,refine_geometry,bake_materials,MODE
 from photo_preparation import texture_inputs
 start=time.perf_counter();shutil.copytree(source,out)
 job=json.loads((out/'job.json').read_text(encoding='utf-8-sig'));job['assetId']='study-mv-'+uuid.uuid4().hex;atomic_json(out/'job.json',job)
 old=json.loads((out/'manifest.json').read_text(encoding='utf-8'))
 photos=json.loads((out/'photo-selection.json').read_text(encoding='utf-8'))['photos']
 chosen={p['view']:next(r for r in photos if r['id']==p['id']) for p in old['inputs']['photos']}
 reviewed=None
 if '--reviewed-view' in sys.argv:
  reviewed=json.loads(Path(sys.argv[sys.argv.index('--reviewed-view')+1]).read_text(encoding='utf-8'))
  row=next(r for r in photos if r['id']==reviewed['photoId'])
  if row['sha256']!=reviewed['sha256'] or reviewed['decision']!='whole-object-confirmed' or reviewed['reviewer']!='agent-visual-review':raise ValueError('Additional view lacks explicit source-bound review')
  row['assessment']=dict(row['assessment'],whole_object=True,view=reviewed['view'],viewBasis='agent-visual-review-with-original-assessment-retained')
  row.update(eligible=True,reason='');chosen[reviewed['view']]=row
  atomic_json(out/'additional-view-review.json',reviewed)
 elif reuse and (source/'additional-view-review.json').exists():
  reviewed=json.loads((source/'additional-view-review.json').read_text(encoding='utf-8'))
  row=next(r for r in photos if r['id']==reviewed['photoId'])
  if row['sha256']!=reviewed['sha256'] or reviewed['reviewer']!='agent-visual-review':raise ValueError('Inherited view review does not match source')
 profile.update(shapeMemoryMode='stream-weights',shapeQualityMode='baseline')
 if not reuse:
  from multiview_reconstruction import generate
  generate(job,profile,out,lambda s:print(s,flush=True),photos,chosen)
  old=json.loads((out/'manifest.json').read_text(encoding='utf-8'))
 shape_seconds=time.perf_counter()-start
 groups=Path(sys.argv[sys.argv.index('--groups')+1]) if '--groups' in sys.argv else None
 plan=prepare(source,analysis,refined,out,groups)
 if '--generated-material' in sys.argv:
  if '--upholstery-recipe' not in sys.argv:raise ValueError('Generated material experiment requires the explicit reviewed part path')
  from generated_material import apply_generated
  material_study=Path(sys.argv[sys.argv.index('--generated-material')+1])
  material_scale=float(sys.argv[sys.argv.index('--material-span-mm')+1])
  apply_generated(material_study,out,plan,material_scale)
 elif '--material-span-mm' in sys.argv:
  material_scale=float(sys.argv[sys.argv.index('--material-span-mm')+1])
  if not np.isfinite(material_scale) or not 10<=material_scale<=2000:raise ValueError('Invalid comparison material span')
  for sample in plan['samples']:
   if sample['kind']=='fabric':sample['tileScaleMm']=material_scale
 if reviewed:plan['analysis']['surfaceEvidence']['geometry']['additionalViewReview']=reviewed
 if not reviewed and (source/'additional-view-review.json').exists():
  plan['analysis']['surfaceEvidence']['geometry']['additionalViewReview']=json.loads((source/'additional-view-review.json').read_text(encoding='utf-8'))
 # Always start finishing from retained inference, never an already finished v10
 # asset with a previously added port or UV seams. Surface retries are idempotent.
 raw=np.load(out/'raw-multiview-shape.npz')
 from mesh_alignment import align
 aligned,_=align(raw['vertices'],raw['faces']);f=np.asarray(raw['faces'],np.int64)
 low,high=aligned.min(0),aligned.max(0);origin=np.array([(low[0]+high[0])/2,(low[1]+high[1])/2,low[2]])
 v=(aligned-origin)*(np.asarray(old['sizeMm'])/(high-low))
 # Published meshes duplicate positions at UV seams. Weld before geometric
 # simplification; otherwise every UV island shrinks into a separate torn patch.
 welded=trimesh.Trimesh(v,f,process=False);welded.merge_vertices();v=np.asarray(welded.vertices);f=np.asarray(welded.faces)
 if '--repair-topology' in sys.argv:
  raise ValueError('Voxel closing was rejected: it destroys cushion separation. See topology-repaired evaluation artifacts.')
 if len(f)>45000:
  import fast_simplification
  v,f=fast_simplification.simplify(v,f,target_count=45000)
 repaired=trimesh.Trimesh(v,f,process=False);repaired.fix_normals(multibody=True);v=np.asarray(repaired.vertices);f=np.asarray(repaired.faces)
 images,records=texture_inputs(old['inputs']['photos'],out,profile)
 cameras=json.loads((out/'camera-fit-diagnostics.json').read_text(encoding='utf-8'))
 face_samples=None
 if '--upholstery-recipe' in sys.argv:
  from upholstery_reconstruction import validate_recipe,build_part_graph,fit_parts
  rp=Path(sys.argv[sys.argv.index('--upholstery-recipe')+1]);part_recipe=json.loads(rp.read_text(encoding='utf-8'))
  source_hashes={p['id']:p['sha256'] for p in photos if p.get('file')}
  validate_recipe(part_recipe,source_hashes)
  accepted={c['id']:c['camera'] for c in cameras if c['accepted']}
  part_recipe,part_fit=fit_parts(part_recipe,part_recipe.get('landmarks',[]),accepted)
  v,f,part_ids,part_report=build_part_graph(part_recipe)
  bindings=[]
  for p in part_recipe['parts']:
   region=next((r for r in plan['analysis']['surfaceEvidence']['regions'] if r['id']==p.get('materialRegionId')),None)
   if region is None:raise ValueError('Part has no source-bound material region')
   bindings.append(region['sampleIndex'])
  face_samples=np.array(bindings,np.int32)[part_ids]
  evidence=plan['analysis']['surfaceEvidence'];evidence['geometry'].update(partReconstruction=part_report,partFit=part_fit,partRecipe=part_recipe,partRecipeHash=hashlib.sha256(rp.read_bytes()).hexdigest(),finalGeometry='reviewed-parametric-part-reconstruction',comparisonBaselineGenerator=old['generator'])
  for p in part_recipe['parts']:
   for o in p['observations']+p.get('seams',[]):
    row=next(r for r in photos if r['id']==o['sourceId'])
    if hashlib.sha256((source/row['file']).read_bytes()).hexdigest()!=o['sourceSha256']:raise ValueError('Part observation bytes changed')
    if not any(s['id']==row['id'] for s in evidence['sources']):
     from PIL import Image
     with Image.open(source/row['file']) as image:pixels=list(image.size)
     evidence['sources'].append(dict(id=row['id'],file=row['file'],sha256=row['sha256'],pixels=pixels))
  atomic_json(out/'upholstery-recipe.json',part_recipe)
  evidence['geometry']['partRecipeHash']=hashlib.sha256((out/'upholstery-recipe.json').read_bytes()).hexdigest()
  from photo_camera import fit,to_world
  from multiview_texture import CAMERAS
  updated=[]
  for row in old['inputs']['photos']:
   forward,right=map(np.asarray,CAMERAS[row['view']]);local=np.column_stack([v@right,v@forward,v[:,2]])
   report=fit(images[row['id']],np.ptp(local,axis=0),{},local,f)
   if report['accepted']:report['camera']=to_world(report['camera'],forward,right)
   updated.append(dict(id=row['id'],view=row['view'],**report))
  cameras=updated;atomic_json(out/'camera-fit-diagnostics.json',cameras)
 if '--refine-cushions' in sys.argv:
  from cushion_refinement import refine
  v,refinement=refine(v,f,images,cameras)
  plan['analysis']['surfaceEvidence']['geometry']['cushionRefinement']=refinement
  atomic_json(out/'cushion-refinement.json',refinement)
  if refinement['status']=='accepted-measured-refinement':
   from photo_camera import fit,to_world
   from multiview_texture import CAMERAS
   updated=[]
   for row in old['inputs']['photos']:
    forward,right=map(np.asarray,CAMERAS[row['view']]);local=np.column_stack([v@right,v@forward,v[:,2]])
    report=fit(images[row['id']],np.ptp(local,axis=0),{},local,f)
    if report['accepted']:report['camera']=to_world(report['camera'],forward,right)
    updated.append(dict(id=row['id'],view=row['view'],**report))
   cameras=updated;atomic_json(out/'camera-fit-diagnostics.json',cameras)
 v,f,base_faces,detail_colors=refine_geometry(v,f,plan,out,records,cameras)
 atlas_resolution=int(sys.argv[sys.argv.index('--atlas-resolution')+1]) if '--atlas-resolution' in sys.argv else 1024
 if atlas_resolution not in (1024,2048):raise ValueError('Study atlas resolution must be 1024 or 2048')
 surface_parts=(part_recipe,part_ids,part_report) if face_samples is not None and '--surface-normals' in sys.argv else None
 v,f,uv,synthesis=bake_materials(v,f,plan,out,records,cameras,base_faces,detail_colors,resolution=atlas_resolution,face_samples=face_samples,surface_parts=surface_parts)
 # xatlas duplicates vertices at UV seams; bind final mesh ranges, not pre-atlas IDs.
 for detail in plan['analysis']['surfaceEvidence']['details']:
  if detail['status']=='verified-observation' and detail['meshFaceRange']:
   lo,hi=detail['meshFaceRange'];ids=f[lo:hi].reshape(-1);detail['meshVertexRange']=[int(ids.min()),int(ids.max()+1)]
 colors=np.ones(v.shape);v,f,uv,colors,removed=clean_surface(v,f,uv,colors)
 if removed:raise ValueError('Detail topology contains degenerate faces')
 atomic_json(out/'mesh.json',dict(version=2,units='mm-x-depth-height',vertices=v.tolist(),triangles=f.reshape(-1).tolist(),uvs=uv.tolist(),colors=colors.tolist()))
 evidence=plan['analysis']['surfaceEvidence'];evidence['geometry'].update(initialShape='comparison-baseline-only-not-used-for-final-geometry' if face_samples is not None else 'retained-hunyuan' if reuse else 'fresh-hunyuan',shapeSeconds=shape_seconds)
 atomic_json(out/'material-plan.json',plan)
 recipe=json.loads((out/'recipe.json').read_text(encoding='utf-8'));quality=json.loads((out/'quality.json').read_text(encoding='utf-8'))
 appearance=dict(contributions=old['inputs']['materialObservations'],coveredTexels=synthesis['observedMaterialTexels'],inferredTexels=synthesis['inferredMaterialTexels'],projection='verified-regions-no-whole-photo-rgb',cameras=cameras,synthesis=synthesis)
 recipe['texture']=appearance;recipe['sources']['evidenced_surface.py']=hashlib.sha256((ROOT/'apps/ue/Tools/evidenced_surface.py').read_bytes()).hexdigest()
 if evidence.get('materialGeneration'):recipe['sources']['generated_material.py']=hashlib.sha256((ROOT/'apps/ue/Tools/generated_material.py').read_bytes()).hexdigest()
 quality['appearance']=appearance;quality['geometry'].update(vertices=len(v),triangles=len(f))
 if face_samples is not None:
  operator_hash=hashlib.sha256((ROOT/'apps/ue/Tools/upholstery_reconstruction.py').read_bytes()).hexdigest()
  recipe['comparisonBaseline']=dict(generator=old['generator'],checkpointHash=old['checkpointHash'],conditioningRole='comparison-baseline-only-not-final-geometry')
  recipe['generator']='Photo-reviewed-upholstery-v1';recipe['sourceRevision']=operator_hash;recipe.pop('checkpointHash',None)
  recipe['geometryRecipeHash']=evidence['geometry']['partRecipeHash'];recipe['sources']['upholstery_reconstruction.py']=operator_hash
  quality['geometry']['generator']='Photo-reviewed-upholstery-v1'
 quality['dimensions']['officialResearch']['summary']='写真から素材と部品の領域を確認し、部位ごとに素材を合成、確認した電源プレートを独立形状として作成した比較用試作です。写真全景は貼り付けていません。奥行き・厚み・隠れた形状・素材の実寸と反射は推定です。実物相当の品質は未合格です。'
 atomic_json(out/'recipe.json',recipe);atomic_json(out/'quality.json',quality)
 sha=lambda name:hashlib.sha256((out/name).read_bytes()).hexdigest()
 old.update(version=10,id=job['assetId'],generatedAt=time.strftime('%Y-%m-%dT%H:%M:%SZ',time.gmtime()),name=old['source']['name']+' / '+next(x['name'] for x in old['source']['variants'] if x['id']==old['variantId'])+' / 写真由来の素材生成 / 部品復元試作',meshHash=sha('mesh.json'),recipeHash=sha('recipe.json'),qualityHash=sha('quality.json'),parts=collision_parts(v,f))
 old['settings']['materialProfile']=MODE;old['settings']['textureResolution']=atlas_resolution;old['materialSynthesis']['mode']=MODE
 if face_samples is not None:
  old.update(version=11,geometryRecipeHash=evidence['geometry']['partRecipeHash'],generator=dict(name='Photo-reviewed-upholstery-v1',sourceRevision=operator_hash,checkpointRevision='not-applicable'))
  old.pop('checkpointHash',None);old['settings']['resolution']=0
  old['name']+=' / 写真を確認した部品別再構成（部品寸法は推定）'
 if evidence.get('materialGeneration'):
  old['name']+=' / AI生成素材試作（模様は推定）'
 for entry in old['materials'].values():entry.update(sha256=sha(entry['file']),width=atlas_resolution,height=atlas_resolution)
 atomic_json(out/'manifest.json',old)
 atomic_json(out/'evidenced-run.json',dict(seconds=time.perf_counter()-start,shapeSeconds=shape_seconds,freshShape=not reuse,assetId=job['assetId'],vertices=len(v),triangles=len(f),sources=len(evidence['sources']),regions=len(evidence['regions']),details=evidence['details']))
 print(json.dumps(dict(id=job['assetId'],seconds=time.perf_counter()-start,details=len(evidence['details']))),flush=True)
