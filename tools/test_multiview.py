from pathlib import Path
import unittest,sys,json,hashlib
root=Path(__file__).resolve().parents[1];sys.path.insert(0,str(root/'apps/ue/Tools'));sys.path.insert(0,str(root/'local-runtime/triposr_packages'))
from multiview_photos import safe_photo,caption_rejection,choose_photos,collect,silhouette_measures,finish_color_match,box_overlap

class MultiviewContract(unittest.TestCase):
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

 def test_caption_isolated_labels_and_configuration_rejection(self):
  v=dict(id='1',name='ブラウン');vs=[v,dict(id='2',name='ブルーグレー')]
  for text in ['旧仕様','サイズ違い','脚を取り外して使用','別売りのオットマン','張地：ブルーグレー']:
   self.assertTrue(caption_rejection(text,v,vs))
 def test_owned_progress_says_how_the_photos_are_used(self):
  from multiview_reconstruction import owned_photo_progress
  text=owned_photo_progress([dict(eligible=True)]*3+[dict(eligible=False)],{})
  self.assertIn('登録写真4枚',text);self.assertIn('写真1枚',text);self.assertIn('最大2枚',text)
 def test_shape_photo_is_the_main_photo_unless_staged(self):
  row=lambda url,deviation,share=.3,eligible=True:dict(url=url,eligible=eligible,foregroundReview=dict(backgroundDeviation=deviation,foregroundShare=share))
  self.assertEqual(choose_photos([row('main',0),row('big',0,.9)],'main')['front']['url'],'main')
  self.assertEqual(choose_photos([row('main',200),row('studio',0)],'main')['front']['url'],'studio')
  self.assertEqual(choose_photos([row('main',200),row('room',180,.9)],'main')['front']['url'],'main')
  self.assertEqual(choose_photos([row('main',0,eligible=False),row('other',0)],'main')['front']['url'],'other')
  with self.assertRaisesRegex(AssertionError,'全体写真を確定できませんでした'):choose_photos([row('main',0,eligible=False)],'main')
 def test_box_overlap(self):
  self.assertAlmostEqual(box_overlap([0,0,10,10],[0,0,10,10]),1.);self.assertEqual(box_overlap([0,0,10,10],[20,20,30,30]),0.);self.assertAlmostEqual(box_overlap([0,0,20,10],[0,0,10,10]),.5)
 def test_silhouette_measures(self):
  import numpy as np
  mask=np.zeros((40,60),bool);mask[10:30,10:50]=True
  rgb=np.full((40,60,3),255,np.uint8)
  m=silhouette_measures(mask,rgb)
  self.assertAlmostEqual(m['aspect'],2.0);self.assertAlmostEqual(m['mirrorIoU'],1.0);self.assertEqual(m['backgroundDeviation'],0.0);self.assertAlmostEqual(m['medianLab'][0],100,1)
  mask[10:30,10:20]=False;mask[10:15,10:20]=True
  self.assertLess(silhouette_measures(mask,rgb)['mirrorIoU'],.9)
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
if __name__=='__main__':unittest.main()
