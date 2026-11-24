from pathlib import Path
import unittest,sys,json,hashlib
root=Path(__file__).resolve().parents[1];sys.path.insert(0,str(root/'apps/ue/Tools'));sys.path.insert(0,str(root/'local-runtime/triposr_packages'))
from multiview_photos import safe_photo,caption_view,caption_rejection,choose_photos,analysis_device,cabinet_panel_view,collect,studio_proportion,side_candidate,silhouette_measures,finish_color_match,studio_front_candidates,view_proportion_mismatch

class MultiviewContract(unittest.TestCase):
 def test_volume_mesh_extracts_a_closed_surface_in_editor_axes(self):
  import numpy as np
  import trimesh
  from multiview_reconstruction import mesh_from_volume

  volume=np.zeros((20,20,20),dtype=np.float32)
  volume[3:8,4:11,5:17]=1
  vertices,faces=mesh_from_volume(volume)
  mesh=trimesh.Trimesh(vertices,faces,process=False)
  self.assertTrue(mesh.is_watertight)
  self.assertTrue(mesh.is_winding_consistent)
  self.assertGreater(mesh.volume,0)
  np.testing.assert_allclose(mesh.extents,[1.18,0.48,0.68],atol=1e-6)
  with self.assertRaises(ValueError):
   mesh_from_volume(np.zeros_like(volume))

 def test_gallery_limit_accepts_128_and_rejects_129_before_fetch(self):
  photo=dict(id='0'*32,url='https://static2.flymee.jp/product_images/x-1/a.jpg',caption='')
  variant=dict(id='v',imageUrl=photo['url'],images=[photo]*128)
  job=dict(source=dict(variants=[variant]),variantId='v')
  def stop_before_fetch(_): raise RuntimeError('reached fetch stage')
  with self.assertRaisesRegex(RuntimeError,'reached fetch stage'):
   collect(job,dict(photoAnalysisBackend='llama.cpp'),root,stop_before_fetch)
  variant['images'].append(photo)
  with self.assertRaises(AssertionError):
   collect(job,dict(photoAnalysisBackend='llama.cpp'),root,stop_before_fetch)

 def test_cabinet_rear_requires_both_construction_and_physical_proportions(self):
  source=dict(name='Side Board',dimensions=dict(widthMm=1168,depthMm=415,heightMm=795))
  front=dict(drawer_fronts=True,cupboard_doors=True,solid_back_panel=False)
  panel=dict(drawer_fronts=False,cupboard_doors=False,solid_back_panel=True)
  broad=dict(bounds=[0,0,818,556],cutEdges=0);narrow=dict(bounds=[0,0,294,557],cutEdges=0)
  self.assertEqual(cabinet_panel_view(source,front,panel,broad),'back')
  self.assertEqual(cabinet_panel_view(source,front,panel,narrow),'unknown')
  self.assertIsNone(cabinet_panel_view(source,front,front,broad))
  self.assertIsNone(cabinet_panel_view(source,panel,panel,broad))
  self.assertIsNone(cabinet_panel_view(source,front,panel,dict(broad,cutEdges=1)))
  self.assertIsNone(cabinet_panel_view(dict(source,name='Sofa'),front,panel,broad))
  self.assertIsNone(cabinet_panel_view(dict(source,dimensions=dict(widthMm=450,depthMm=415,heightMm=795)),front,panel,narrow))
  self.assertIsNone(cabinet_panel_view(source,front,panel,dict(bounds=[0,0,600,600],cutEdges=0)))
 def test_analysis_reserves_editor_gpu_memory(self):
  self.assertEqual(analysis_device(True,8*1024**3),'cpu')
  self.assertEqual(analysis_device(True,12*1024**3),'cuda')
  self.assertEqual(analysis_device(False,24*1024**3),'cpu')
 def test_caption_isolated_labels_and_configuration_rejection(self):
  self.assertEqual(caption_view('背面イメージ'),'back')
  self.assertEqual(caption_view('右側面写真'),'right')
  for text in ['背面も同じ仕上げです','正面から見た背面の説明','背面のダボ穴拡大','左側面を含む正面']:
   self.assertIsNone(caption_view(text))
  v=dict(id='1',name='ブラウン');vs=[v,dict(id='2',name='ブルーグレー')]
  for text in ['旧仕様','サイズ違い','脚を取り外して使用','別売りのオットマン','張地：ブルーグレー']:
   self.assertTrue(caption_rejection(text,v,vs))
 def test_duplicate_photo_and_duplicate_view_never_qualify(self):
  def row(view,sha,url):return dict(eligible=True,sha256=sha,url=url,assessment=dict(view=view,confidence=.99))
  a=row('front','a','primary');b=row('back','b','other')
  self.assertEqual(set(choose_photos([a,b],'primary')),{'front','back'})
  self.assertEqual(set(choose_photos([a],'primary')),{'front'})
  side=row('left','s','primary');front=row('front','f','other')
  self.assertIs(choose_photos([side,front],'primary')['front'],front)
  self.assertEqual(set(choose_photos([a,row('front','b','other')],'primary')),{'front'})
  for bad in [[a,row('back','a','copy')],[row('left','a','left'),b],[]]:
   with self.assertRaises(AssertionError):choose_photos(bad,'primary')
 def test_owned_progress_distinguishes_photo_count_from_shape_views(self):
  from multiview_reconstruction import owned_photo_progress
  front=dict(eligible=True,assessment=dict(view='front'))
  side=dict(eligible=True,assessment=dict(view='left'))
  self.assertIn('同じ正面方向に分類',owned_photo_progress([front]*5,{'front':front}))
  self.assertIn('別方向の全体写真を確定できず',owned_photo_progress([front,dict(eligible=False)],{'front':front}))
  self.assertEqual(owned_photo_progress([front,side],{'front':front,'left':side}),'登録写真2枚を確認。形状入力は2方向です。')
 def test_studio_side_profile_recovered_only_from_listed_proportions(self):
  # Real measurements: PSF SOFA 2P 1500x870x820, gallery side/front/blue side (job 73BF938A).
  source=dict(name='PSF SOFA 2P',dimensions=dict(widthMm=1500,depthMm=870,heightMm=820))
  studio=lambda aspect,**k:dict(dict(cutEdges=0,aspect=aspect,mirrorIoU=.76,backgroundDeviation=0.),**k)
  self.assertEqual(studio_proportion(source,studio(1.11)),'side')
  self.assertEqual(studio_proportion(source,studio(1.80)),'broad')
  self.assertIsNone(studio_proportion(source,studio(1.45)))            # three-quarter: neither proportion
  self.assertIsNone(studio_proportion(source,studio(1.11,cutEdges=1)))
  self.assertIsNone(studio_proportion(source,studio(1.11,backgroundDeviation=219.)))  # staged room photo
  self.assertIsNone(studio_proportion(dict(source,dimensions=dict(widthMm=900,depthMm=870,heightMm=820)),studio(1.08)))
  # Median foreground CIELAB measured on the real photos: brown main, brown side, blue-gray side.
  main=dict(medianLab=[41.9,17.1,23.0]);brown=[39.7,15.6,20.5];blue=[31.9,1.0,-7.1]
  rejected=lambda **a:dict(reason='visual-association-or-view-unresolved',caption='',foregroundReview=studio(1.11,medianLab=brown),
                           assessment=dict(dict(same_product=True,same_finish=True,same_configuration=True,whole_object=False,view='right'),**a))
  self.assertTrue(side_candidate(source,rejected(),main))
  self.assertTrue(side_candidate(source,rejected(same_product=False,same_configuration=False),main))
  self.assertFalse(side_candidate(source,rejected(same_finish=False),main))     # blue-gray side of the brown sofa
  self.assertFalse(side_candidate(source,dict(rejected(),reason='different-variant-caption'),main))
  self.assertFalse(side_candidate(source,dict(rejected(),caption='背面イメージ'),main))
  self.assertFalse(side_candidate(source,dict(rejected(),foregroundReview=studio(1.80,medianLab=brown)),main))
  # VLM said same finish, but colour disagrees (blue-gray side; PORTO walnut end vs natural main).
  self.assertFalse(side_candidate(source,dict(rejected(),foregroundReview=studio(1.11,medianLab=blue)),main))
  self.assertFalse(finish_color_match(dict(medianLab=[73.4,9.9,39.2]),dict(medianLab=[46.7,18.4,21.4])))
  self.assertFalse(side_candidate(source,rejected(),None))
 def test_silhouette_measures(self):
  import numpy as np
  mask=np.zeros((40,60),bool);mask[10:30,10:50]=True
  rgb=np.full((40,60,3),255,np.uint8)
  m=silhouette_measures(mask,rgb)
  self.assertAlmostEqual(m['aspect'],2.0);self.assertAlmostEqual(m['mirrorIoU'],1.0);self.assertEqual(m['backgroundDeviation'],0.0);self.assertAlmostEqual(m['medianLab'][0],100,1)
  mask[10:30,10:20]=False;mask[10:15,10:20]=True
  self.assertLess(silhouette_measures(mask,rgb)['mirrorIoU'],.9)
 def test_verified_studio_front_replaces_staged_main_for_shape(self):
  def row(view,sha,url,**a):return dict(eligible=True,sha256=sha,url=url,assessment=dict(dict(view=view,confidence=.98),**a))
  main=row('front','m','primary');studio=row('front','s','studio');back=row('back','b','back')
  self.assertEqual(choose_photos([main,studio,back],'primary')['front']['sha256'],'m')
  studio['assessment']['shapeFront']=True
  chosen=choose_photos([main,studio,back],'primary')
  self.assertEqual(chosen['front']['sha256'],'s');self.assertEqual(chosen['back']['sha256'],'b')
  self.assertEqual(choose_photos([row('front','a','x',confidence=.9),row('front','b','y',confidence=.95)],'z')['front']['sha256'],'b')
 def test_studio_front_candidates_only_for_staged_main(self):
  # SALA SIDE BOARD 117 measurements (job 8F67E759): staged main, studio fronts, studio side, studio back.
  source=dict(name='SALA Side Board 117',dimensions=dict(widthMm=1168,depthMm=415,heightMm=795))
  review=lambda aspect,bg,mirror,lab:dict(cutEdges=0,aspect=aspect,backgroundDeviation=bg,mirrorIoU=mirror,medianLab=lab)
  staged=review(1.31,55.,.93,[57.,12.,40.]);primary=dict(sha256='m')
  def row(sha,view,rv,eligible=True):return dict(sha256=sha,eligible=eligible,assessment=dict(view=view),foregroundReview=rv)
  photos=[row('m','front',staged),row('a','front',review(1.48,0.,.993,[60.1,11.9,34.9])),row('b','front',review(1.40,0.,.929,[60.,12.,35.])),
          row('side','front',review(.53,0.,.93,[60.,12.,35.])),row('back','back',review(1.47,0.,.991,[60.,12.,35.])),
          row('walnut','front',review(1.48,0.,.99,[35.,18.,20.])),row('room','front',review(1.48,49.,.85,[60.,12.,35.])),
          row('ineligible','front',review(1.48,0.,.99,[60.,12.,35.]),eligible=False)]
  self.assertEqual([r['sha256'] for r in studio_front_candidates(source,photos,primary,staged)],['a','b'])
  self.assertEqual(studio_front_candidates(source,photos,primary,dict(staged,backgroundDeviation=0.)),[])
  self.assertEqual(studio_front_candidates(source,photos,primary,None),[])
 def test_photo_detail_keeps_creases_and_removes_lighting_and_rim(self):
  import numpy as np
  from multiview_texture import photo_detail
  photo=np.zeros((400,400,4),np.float32);photo[50:350,50:350,3]=1
  ramp=np.linspace(.3,.9,400)[None,:]                     # broad studio lighting gradient
  photo[:,:,:3]=ramp[:,:,None];photo[195:200,100:300,:3]*=.5  # a thin dark crease
  photo[50:350,50:53,:3]=.05                                # dark silhouette rim
  d=photo_detail(photo).mean(-1)
  self.assertLess(abs(d[120,120]-1),.05);self.assertLess(abs(d[120,300]-1),.05)   # lighting divided out
  self.assertLess(d[197,200],.7)                                                   # crease kept
  self.assertEqual(d[200,51],1.);self.assertEqual(d[10,10],1.)                    # rim and background neutral
 def test_photo_detail_keeps_board_colour_difference_but_not_lighting(self):
  import numpy as np
  from multiview_texture import photo_detail
  photo=np.zeros((400,400,4),np.float32);photo[50:350,50:350,3]=1
  photo[:,:,:3]=np.linspace(.4,.8,400)[None,:,None]          # broad lighting gradient
  photo[50:350,190:230,:3]*=np.array([1.,.8,.6])              # one darker, warmer board (~4% of the object)
  d=photo_detail(photo)
  self.assertLess(d[200,210,2],.75);self.assertLess(d[200,210,2],d[200,210,0]-.2)   # board colour kept
  self.assertLess(np.abs(d[200,100]-1).max(),.06);self.assertLess(np.abs(d[200,320]-1).max(),.06)  # lighting removed
 def test_view_label_must_agree_with_listed_proportions(self):
  # Real measurements: AV Board 1200x400x450 (gallery c17aee labelled "left"), SALA 1168x415x795, PSF 1500x870x820.
  row=lambda view,aspect,cut=0:dict(assessment=dict(view=view),foregroundReview=dict(aspect=aspect,cutEdges=cut))
  av=dict(dimensions=dict(widthMm=1200,depthMm=400,heightMm=450))
  self.assertTrue(view_proportion_mismatch(av,row('left',3.96)))      # high-angle photo is not a side
  self.assertFalse(view_proportion_mismatch(av,row('front',2.66)))
  self.assertFalse(view_proportion_mismatch(av,row('back',2.72)))
  self.assertTrue(view_proportion_mismatch(av,row('front',.9)))       # an end view is not a front
  self.assertFalse(view_proportion_mismatch(av,row('left',3.96,cut=1)))   # cropped outline proves nothing
  sala=dict(dimensions=dict(widthMm=1168,depthMm=415,heightMm=795))
  self.assertFalse(view_proportion_mismatch(sala,row('left',.53)))
  psf=dict(dimensions=dict(widthMm=1500,depthMm=870,heightMm=820))
  self.assertFalse(view_proportion_mismatch(psf,row('front',1.80)));self.assertFalse(view_proportion_mismatch(psf,row('front',2.6)))  # oblique front
  self.assertFalse(view_proportion_mismatch(psf,row('unknown',9.)))
 def test_photo_url_boundaries(self):
  self.assertTrue(safe_photo('https://static2.flymee.jp/product_images/525b-105853/real.jpg','105853'))
  for url in ['https://example.com/photo.jpg','http://static2.flymee.jp/product_images/x-105853/a.jpg','https://static2.flymee.jp/product_images/x-999/a.jpg','https://static2.flymee.jp/product_images/x-105853/../a.jpg']:
   self.assertFalse(safe_photo(url,'105853'))
 def test_owned_photo_reads_only_the_registered_folder(self):
  import tempfile
  from multiview_photos import download
  owned='a'*32;photo='b'*32+'.jpg'
  with tempfile.TemporaryDirectory() as temp:
   folder=Path(temp)/'own-photos'/owned;folder.mkdir(parents=True);(folder/photo).write_bytes(b'jpegbytes')
   (Path(temp)/'own-photos'/('c'*32)).mkdir();(Path(temp)/'own-photos'/('c'*32)/photo).write_bytes(b'other')
   out=Path(temp)/'input.bin'
   self.assertEqual(download(f'yohaku-own://{owned}/{photo}',out,f'own-{owned}',temp),hashlib.sha256(b'jpegbytes').hexdigest())
   self.assertEqual(out.read_bytes(),b'jpegbytes')
   bad=[(f'yohaku-own://{"c"*32}/{photo}',f'own-{owned}',temp),  # another registration's photo
        (f'yohaku-own://{owned}/../{photo}',f'own-{owned}',temp),
        (f'yohaku-own://{owned}/{"d"*32}.jpg',f'own-{owned}',temp),  # not registered
        (f'yohaku-own://{owned}/{photo}',f'own-{owned}',''),         # no library root
        (f'https://static2.flymee.jp/product_images/x-1/a.jpg',f'own-{owned}',temp),
        (f'yohaku-own://{owned}/{photo}','105853',temp)]            # web product never reads local files
   for url,product,base in bad:
    with self.assertRaises(Exception):download(url,out,product,base)
 def test_real_two_product_evidence(self):
  for product in ['av','psf']:
   path=root/'artifacts/multiview'/product;m=json.loads((path/'manifest.json').read_text(encoding='utf-8'))
   self.assertEqual(m['version'],4);photos=m['inputs']['photos'];self.assertGreaterEqual(len({p['sha256'] for p in photos}),2)
   self.assertGreaterEqual(len({p['view'] for p in photos}),2)
   self.assertGreaterEqual(sum(p['texels']>=100 for p in m['inputs']['textureContributions']),2)
   c=json.loads((path/'conditioning.json').read_text());self.assertEqual(c['embeddingShape'],[1,1370*len(photos),1536])
   self.assertEqual({p['id'] for p in c['inputs']},set(m['inputs']['geometryInputIds']))
   for photo in photos:
    self.assertEqual(hashlib.sha256((path/photo['file']).read_bytes()).hexdigest(),photo['sha256'])
    self.assertEqual(hashlib.sha256((path/photo['processedFile']).read_bytes()).hexdigest(),photo['processedSha256'])
if __name__=='__main__':unittest.main()
