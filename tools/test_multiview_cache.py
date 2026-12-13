from pathlib import Path
import unittest,tempfile,sys,json,copy,shutil,importlib.util
from unittest.mock import patch
root=Path(__file__).resolve().parents[1]
import multiview_cache as cache
import _testboot  # shared sys.path setup (tools/_testboot.py)

class MultiviewCache(unittest.TestCase):
 def setUp(self):
  self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup);self.folder=Path(self.temp.name)
 def photos(self):
  return [dict(id=str(i)*32,url='https://static2.flymee.jp/product_images/x-1/'+str(i)+'.jpg',caption=view,sha256=str(i)*64,file='input-'+str(i)*32+'.bin',eligible=True,reason='',assessment=dict(same_product=True,same_finish=True,same_configuration=True,whole_object=True,view=view,confidence=.99)) for i,view in [(1,'front'),(2,'back')]]
 def test_failed_generation_never_publishes_assessment_cache(self):
  from multiview_reconstruction import reconstruct
  profile=dict(_cacheRoot=str(self.folder),_cacheKeys=dict(analysis='a'*64,generation='b'*64));photos=self.photos();chosen={p['assessment']['view']:p for p in photos}
  with patch('multiview_photos.collect',return_value=(photos,chosen)),patch('multiview_reconstruction.generate',side_effect=RuntimeError('injected failure')):
   with self.assertRaises(RuntimeError):reconstruct(dict(source=dict(productId='1')),profile,self.folder,lambda s:None)
  self.assertFalse((self.folder/'analysis').exists());self.assertFalse((self.folder/'results').exists())
 def test_analysis_corruption_and_identity_mismatch_are_misses(self):
  photos=self.photos();key='a'*64
  cache.write(self.folder,'analysis',key,dict(photos=photos))
  self.assertEqual(cache.load_analysis(self.folder,key,photos),photos)
  changed=copy.deepcopy(photos);changed[0]['sha256']='f'*64
  self.assertIsNone(cache.load_analysis(self.folder,key,changed))
  changed=copy.deepcopy(photos);changed[0]['caption']='other finish'
  self.assertIsNone(cache.load_analysis(self.folder,key,changed))
  changed=copy.deepcopy(photos);changed[1]['assessment']['view']='front'
  cache.write(self.folder,'analysis',key,dict(photos=changed))
  self.assertIsNotNone(cache.load_analysis(self.folder,key,photos)) # One photo makes the shape.
  path=self.folder/'analysis'/(key+'.json');record=json.loads(path.read_text());record['payload']['photos'][0]['eligible']=False;path.write_text(json.dumps(record))
  self.assertIsNone(cache.load_analysis(self.folder,key,photos))
 def test_single_result_requires_annotated_v13(self):
  from multiview_photos import SINGLE_MODE,SINGLE_WARNING
  fixture=root/'apps/ue/Tools/ReviewedModels/study-mv-95e71e21fbd04eafbc780b6ece569649';manifest=json.loads((fixture/'manifest.json').read_text(encoding='utf-8'))
  models=self.folder/'Models';installed=models/manifest['id'];installed.mkdir(parents=True)
  for name in cache.result_files(manifest):shutil.copyfile(fixture/name,installed/name)
  shutil.copyfile(fixture/'conditioning.json',installed/'conditioning.json')
  manifest['version']=13;manifest['inputs']['photos']=manifest['inputs']['photos'][:1]
  for name in ['recipe','quality']:
   path=installed/(name+'.json');record=json.loads(path.read_text(encoding='utf-8'));record.update(reconstructionMode=SINGLE_MODE,warning=SINGLE_WARNING);path.write_text(json.dumps(record),encoding='utf-8');manifest[name+'Hash']=cache.digest(path)
  manifest.update(reconstructionMode=SINGLE_MODE,warning=SINGLE_WARNING)
  key='d'*64;job=dict(candidateId=manifest['candidateId'],variantId=manifest['variantId'],source=manifest['source']);chosen={'front':manifest['inputs']['photos'][0]};out=self.folder/'out';out.mkdir()
  def save():
   (installed/'manifest.json').write_text(json.dumps(manifest));cache.write(self.folder,'results',key,dict(id=manifest['id'],manifestHash=cache.digest(installed/'manifest.json')))
  save();self.assertTrue(cache.reuse(self.folder,key,models,job,out,chosen))
  for field,value in [('version',9),('reconstructionMode','multiview'),('warning','')]:
   original=manifest[field];manifest[field]=value;save();self.assertFalse(cache.reuse(self.folder,key,models,job,out,chosen));manifest[field]=original
  # Result-file hashes must remain bound even when the warning is present.
  save();(installed/'quality.json').write_text('{}');self.assertFalse(cache.reuse(self.folder,key,models,job,out,chosen))
 def test_context_invalidates_on_inputs_models_and_code(self):
  for name in ['material_synthesis.py','comfy_runtime.py','segmentation.py','shape_generation.py','surface_colour.py','surface_normals.py','photo_registration.py','glass_surface.py','invented_openings.py','quantized_photo.py','generation-models.json','photo_preparation.py','mesh_photo_camera.py','dimension_fit.py','photo_camera.py','mesh_alignment.py','multiview_cache.py','multiview_photos.py','multiview_reconstruction.py','multiview_texture.py','surface_parts.py','texture_baker.py','reconstruction_recipe.py','local-3d-worker.py']:
   shutil.copyfile(root/'apps/ue/Tools'/name,self.folder/name)
  for name in ['reviewed_reconstruction.py','surface_detail.py','upholstery_reconstruction.py','evidenced_surface.py','local_material_generation.py','local_material_client.py','owned_process_group.py','observed_parts.py']:shutil.copyfile(root/'apps/ue/Tools'/name,self.folder/name)
  spec=importlib.util.spec_from_file_location('isolated_cache',self.folder/'multiview_cache.py');module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
  profile=dict(comfyRoot=str(root));identity=patch('quantized_photo.identity',side_effect=lambda p:dict(model=self.model));self.model='a';identity.start();self.addCleanup(identity.stop)
  photos=self.photos();job=dict(source=dict(productId='1',retrievedAt='first',dimensionEvidence=dict(retrievedAt='first',evidenceHash='a'*64),dimensions=dict(widthMm=1000),variants=[dict(id='v',name='wood',images=[dict(id=p['id'],url=p['url'],caption=p['caption']) for p in photos])]),variantId='v',candidateId='candidate',seed=42)
  initial=module.context(job,profile,photos)
  changed=copy.deepcopy(job);changed['source']['retrievedAt']='later';changed['source']['dimensionEvidence']['retrievedAt']='later';self.assertEqual(module.context(changed,profile,photos),initial)
  for mutate in [lambda j:j['source']['dimensionEvidence'].update(evidenceHash='b'*64),lambda j:j.update(variantId='other'),lambda j:j['source']['dimensions'].update(widthMm=2000),lambda j:j['source']['variants'][0]['images'][0].update(caption='different')]:
   changed=copy.deepcopy(job);mutate(changed);self.assertNotEqual(module.context(changed,profile,photos)['analysis'],initial['analysis'])
  changed=copy.deepcopy(job);changed['seed']=43;after=module.context(changed,profile,photos);self.assertEqual(after['analysis'],initial['analysis']);self.assertNotEqual(after['generation'],initial['generation'])
  changed=copy.deepcopy(photos);changed[0]['sha256']='f'*64;self.assertNotEqual(module.context(job,profile,changed)['analysis'],initial['analysis'])
  self.model='b';self.assertNotEqual(module.context(job,profile,photos)['analysis'],initial['analysis']);self.model='a'
  module.MODELS_DIGEST='0'*64;changed=module.context(job,profile,photos);self.assertNotEqual(changed['generation'],initial['generation'])
  spec.loader.exec_module(module);initial=module.context(job,profile,photos)
  with (self.folder/'multiview_texture.py').open('a') as stream:stream.write('\n# changed')
  after=module.context(job,profile,photos);self.assertEqual(after['analysis'],initial['analysis']);self.assertNotEqual(after['generation'],initial['generation'])
  before_camera=after
  with (self.folder/'photo_camera.py').open('a') as stream:stream.write('\n# camera correction changed')
  after=module.context(job,profile,photos);self.assertEqual(after['analysis'],before_camera['analysis']);self.assertNotEqual(after['generation'],before_camera['generation'])
 def test_result_reuse_binds_candidate_and_validates_every_file(self):
  fixture=root/'apps/ue/Tools/ReviewedModels/study-mv-95e71e21fbd04eafbc780b6ece569649';manifest=json.loads((fixture/'manifest.json').read_text(encoding='utf-8'))
  from multiview_photos import SINGLE_MODE,SINGLE_WARNING
  models=self.folder/'Models';models.mkdir();installed=models/manifest['id'];installed.mkdir()
  files=cache.result_files(manifest);files['conditioning.json']=None
  for name in files:shutil.copyfile(fixture/name,installed/name)
  manifest['version']=13;manifest['inputs']['photos']=manifest['inputs']['photos'][:1];manifest.update(reconstructionMode=SINGLE_MODE,warning=SINGLE_WARNING)
  for name in ['recipe','quality']:
   path=installed/(name+'.json');record=json.loads(path.read_text(encoding='utf-8'));record.update(reconstructionMode=SINGLE_MODE,warning=SINGLE_WARNING);path.write_text(json.dumps(record),encoding='utf-8');manifest[name+'Hash']=cache.digest(path)
  (installed/'manifest.json').write_text(json.dumps(manifest))
  key='b'*64;cache.write(self.folder,'results',key,dict(id=manifest['id'],manifestHash=cache.digest(installed/'manifest.json')))
  job=dict(candidateId=manifest['candidateId'],variantId=manifest['variantId'],source=manifest['source']);out=self.folder/'job';out.mkdir()
  chosen={p['view']:p for p in manifest['inputs']['photos']}
  self.assertTrue(cache.reuse(self.folder,key,models,job,out,chosen));self.assertEqual(cache.digest(out/'manifest.json'),cache.digest(installed/'manifest.json'))
  wrong=copy.deepcopy(chosen);wrong['front']['id']='f'*32;self.assertFalse(cache.reuse(self.folder,key,models,job,out,wrong))
  wrong=copy.deepcopy(chosen);wrong['front']['sha256']='f'*64;self.assertFalse(cache.reuse(self.folder,key,models,job,out,wrong))
  wrong=copy.deepcopy(chosen);wrong['left']=wrong.pop('front');self.assertFalse(cache.reuse(self.folder,key,models,job,out,wrong))
  wrong=copy.deepcopy(job);wrong['candidateId']='other';self.assertFalse(cache.reuse(self.folder,key,models,wrong,out,chosen))
  wrong=copy.deepcopy(job);wrong['source']['dimensions']['widthMm']+=1;self.assertFalse(cache.reuse(self.folder,key,models,wrong,out,chosen))
  (installed/'base-color.png').write_bytes(b'corrupt');self.assertFalse(cache.reuse(self.folder,key,models,job,out,chosen))
  self.assertFalse(cache.reuse(self.folder,'c'*64,models,job,out,chosen))

 def test_photo_thumbnails_skip_invalid_images_and_bind_the_review_output(self):
  from PIL import Image
  from multiview_reconstruction import photo_thumbnails
  ident='4'*32
  Image.new('RGB',(480,240),(100,140,210)).save(self.folder/'input.png')
  (self.folder/'damaged.jpg').write_bytes(b'invalid')
  result=photo_thumbnails([dict(id=ident,file='input.png'),dict(id='5'*32,file='damaged.jpg')],self.folder)
  preview=self.folder/f'review-{ident}.jpg'
  self.assertEqual(result,[dict(id=ident,sha256=cache.digest(preview))])
  with Image.open(preview) as image:
   self.assertEqual(image.size,(160,80))

class SourceContext(unittest.TestCase):
 def test_material_text_and_record_schema_do_not_change_the_reuse_key(self):
  old=dict(schemaVersion=4,productId='1',name='n',dimensions=dict(widthMm=1),variants=[],retrievedAt='a')
  saved_again=dict(old,schemaVersion=5,materialText='張地：ポリエステル',retrievedAt='b')
  self.assertEqual(cache.source_context(old),cache.source_context(saved_again))
  self.assertEqual(cache.key(cache.source_context(old)),cache.key(cache.source_context(saved_again)))
 def test_other_source_fields_still_matter(self):
  old=dict(schemaVersion=4,productId='1',name='n',dimensions=dict(widthMm=1),variants=[])
  self.assertNotEqual(cache.source_context(old),cache.source_context(dict(old,name='other')))
  self.assertNotEqual(cache.source_context(old),cache.source_context(dict(old,dimensions=dict(widthMm=2))))

if __name__=='__main__':unittest.main()
