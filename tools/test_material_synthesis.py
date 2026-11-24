from pathlib import Path
import sys,unittest,json,tempfile,hashlib,types
from unittest.mock import patch
from PIL import Image
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'apps/ue/Tools'));sys.path.append(str(Path(__file__).resolve().parents[1]/'local-runtime/triposr_packages'))
import numpy as np
from material_synthesis import interior_patch,seamless_tile,generate_atlas,prepare,MODE

class Materials(unittest.TestCase):
 def test_patch_is_exact_original_crop_and_not_background(self):
  rgb=np.ones((180,240,3),np.float32);alpha=np.zeros((180,240),np.float32)
  rng=np.random.default_rng(5)
  rgb[30:160,35:210]=np.clip(np.array([.12,.25,.42])+rng.normal(0,.005,(130,175,3)),0,1);alpha[30:160,35:210]=1
  patch,box=interior_patch(rgb,alpha,[0,0,1000,1000]);x0,y0,x1,y1=box
  self.assertTrue(np.array_equal(patch,rgb[y0:y1,x0:x1]));self.assertTrue(np.all(alpha[y0:y1,x0:x1]>.98))
  self.assertTrue(all(type(v) is int for v in box));json.dumps(box)
 def test_periodic_finite_texture_preserves_material_color(self):
  rng=np.random.default_rng(42);patch=np.clip(np.array([.12,.25,.42])+rng.normal(0,.02,(24,80,3)),0,1)
  tile=seamless_tile(patch)
  self.assertTrue(np.isfinite(tile).all());self.assertTrue(np.array_equal(tile[:,0],tile[:,-1]));self.assertTrue(np.array_equal(tile[0],tile[-1]))
  self.assertLess(np.max(np.abs(np.mean(tile,(0,1))-np.median(patch,(0,1)))),.02)
 def test_empty_tiny_or_invalid_regions_are_not_samples(self):
  with self.assertRaises(ValueError):interior_patch(np.zeros((32,32,3)),np.zeros((32,32)),[0,0,1000,1000])
  with self.assertRaises(ValueError):interior_patch(np.zeros((32,32,3)),np.ones((32,32)),[500,0,100,1000])
  with self.assertRaises(ValueError):seamless_tile(np.zeros((2,2,3)))
 def test_minor_low_material_does_not_spread_to_unseen_upper_body(self):
  with tempfile.TemporaryDirectory() as temp:
   out=Path(temp);rgb=np.full((32,64,3),[35,60,100],np.uint8);rgb[:,32:]=[180,130,70]
   Image.fromarray(rgb).save(out/'photo.png');sha=hashlib.sha256((out/'photo.png').read_bytes()).hexdigest()
   samples=[]
   for kind,box in [('fabric',[0,0,16,16]),('wood',[32,0,48,16])]:
    x0,y0,x1,y1=box;p=rgb[y0:y1,x0:x1]
    samples.append(dict(kind=kind,samplePixels=box,sampleSha256=hashlib.sha256(p.tobytes()).hexdigest(),meanRgb=(p[0,0]/255).tolist(),tileScaleMm=100,status='observed-interior-sample'))
   yy,xx=np.mgrid[:32,:32];positions=np.stack((xx*20,np.zeros_like(xx),yy*20),axis=2).astype(float)
   normals=np.zeros_like(positions);normals[:,:,1]=1;valid=np.ones((32,32),bool);seen=np.zeros_like(valid);seen[:2]=True;seen[20:]=True
   observed=np.broadcast_to(np.array(samples[0]['meanRgb']),(32,32,3)).copy();observed[:2]=samples[1]['meanRgb']
   record=generate_atlas(positions,normals,valid,observed,seen,dict(mode=MODE,sourceId='p',sourceSha256=sha,samples=samples),out,[dict(id='p',file='photo.png')])
   rough=np.asarray(Image.open(out/'roughness.png'))[::-1]
   self.assertGreater(rough[10,10],200);self.assertLess(rough[0,10],160);self.assertFalse(record['photoRgbProjected'])
 def test_minority_material_continues_only_close_to_where_it_was_seen(self):
  # ADR-041: a minority material seen on a front face (nora: the glass door) must not take over the unseen top of the
  # case; right beside where it was photographed it continues.
  with tempfile.TemporaryDirectory() as temp:
   out=Path(temp);rgb=np.full((32,64,3),[35,60,100],np.uint8);rgb[:,32:]=[180,130,70]
   Image.fromarray(rgb).save(out/'photo.png');sha=hashlib.sha256((out/'photo.png').read_bytes()).hexdigest()
   samples=[]
   for kind,box in [('fabric',[0,0,16,16]),('wood',[32,0,48,16])]:
    x0,y0,x1,y1=box;p=rgb[y0:y1,x0:x1]
    samples.append(dict(kind=kind,samplePixels=box,sampleSha256=hashlib.sha256(p.tobytes()).hexdigest(),meanRgb=(p[0,0]/255).tolist(),tileScaleMm=100,status='observed-interior-sample'))
   yy,xx=np.mgrid[:32,:64].astype(float)
   front=xx<32
   positions=np.where(front[...,None],np.stack((xx*20,np.zeros_like(xx),yy*20),2),np.stack(((xx-32)*20,(yy+1)*20,np.full_like(xx,620)),2))
   normals=np.zeros_like(positions);normals[front,1]=-1;normals[~front,2]=1
   valid=np.ones((32,64),bool);seen=front.copy();seen[24:,28:32]=False          # top unseen; a corner of the band unseen
   observed=np.broadcast_to(np.array(samples[0]['meanRgb']),(32,64,3)).copy();observed[24:32,:32]=samples[1]['meanRgb']
   generate_atlas(positions,normals,valid,observed,seen,dict(mode=MODE,sourceId='p',sourceSha256=sha,samples=samples),out,[dict(id='p',file='photo.png')])
   rough=np.asarray(Image.open(out/'roughness.png'))[::-1]
   self.assertLess(rough[28,28],160)                       # unseen texel beside the photographed band: wood continues
   self.assertGreater(rough[2,40],200);self.assertGreater(rough[16,50],200)   # unseen top: the majority (fabric)
 def test_material_analysis_timeout_retains_explicit_estimate(self):
  class Analyzer:
   def __init__(self,*args,**kwargs):self.evidence=dict(model='verified-test-model')
   def __enter__(self):raise TimeoutError('test timeout')
   def __exit__(self,*args):pass
  with tempfile.TemporaryDirectory() as temp:
   out=Path(temp);rgb=np.full((32,32,3),100,np.uint8);image=Image.fromarray(rgb);image.save(out/'source.png')
   rgba=np.dstack((rgb,np.full((32,32),255,np.uint8)))
   photo=dict(file='source.png',id='p',sha256=hashlib.sha256((out/'source.png').read_bytes()).hexdigest())
   with patch('quantized_photo.Analyzer',Analyzer),patch('photo_preparation.cutout',return_value=(Image.fromarray(rgba),{})):
    result=prepare(dict(source=dict(dimensions=dict(widthMm=1000))),dict(segmentationModelRoot=temp),out,photo,lambda _:None)
   self.assertEqual(result['samples'][0]['samplePixels'],[])
   self.assertEqual(result['samples'][0]['status'],'colour-estimate-insufficient-sample')
   self.assertIn('test timeout',result['analysis']['failure'])
class Exemplar(unittest.TestCase):
 def test_hidden_face_tile_excludes_photographed_gaps(self):
  # A drawer gap inside the photographed material must not be repeated over every hidden face (cardboard dashes).
  from material_synthesis import photo_exemplar
  rng=np.random.default_rng(1);photo=np.zeros((300,300,4),np.float32)
  photo[20:280,20:280,:3]=np.clip(np.array([.75,.58,.40])+rng.normal(0,.01,(260,260,3)),0,1);photo[20:280,20:280,3]=1
  for row in range(70,280,80):photo[row:row+4,20:280,:3]=.08                     # shelf fronts / drawer gaps
  yy,xx=np.mgrid[:300,:300];region=(photo[:,:,3]>.5)
  views=dict(xy=np.stack([xx,yy],-1).astype(np.float32),view=np.where(region,0,-1),
   views=[(photo,dict(target=[0,0,0],normal=[0,0,1],right=[1,0,0],up=[0,1,0],distance=1000.,focal=1000.,center=[150,150]))])
  tile,scale=photo_exemplar(region,np.zeros((300,300,3)),views,np.array([.75,.58,.40]),np.ones(3))
  light=tile@np.array([.2126,.7152,.0722])
  self.assertGreater(light.min(),light.mean()*.6)
  self.assertGreater(scale,100)
class SampleValidation(unittest.TestCase):
 def test_wood_sample_taken_from_the_blue_seat_is_resampled_from_the_legs(self):
  from material_synthesis import validate_samples
  rng=np.random.default_rng(3);rgb=np.zeros((120,160,3),np.float32);alpha=np.zeros((120,160),np.float32)
  rgb[10:80,10:150]=np.clip(np.array([.04,.17,.26])+rng.normal(0,.004,(70,140,3)),0,1);alpha[10:80,10:150]=1   # blue seat
  rgb[80:118,20:50]=np.clip(np.array([.72,.58,.36])+rng.normal(0,.004,(38,30,3)),0,1);alpha[80:118,20:50]=1  # wooden leg
  samples=[dict(kind='fabric',samplePixels=[20,20,40,40],sampleSha256='',meanRgb=[.04,.17,.26],tileScaleMm=200,status='observed-interior-sample'),
   dict(kind='wood',samplePixels=[60,30,70,40],sampleSha256='',meanRgb=[.01,.31,.47],tileScaleMm=93,status='observed-interior-sample')]
  rejected=[];result=validate_samples(samples,rgb,alpha,rejected)
  wood=next(s for s in result if s['kind']=='wood')
  np.testing.assert_allclose(wood['meanRgb'],[.72,.58,.36],atol=.03)
  x0,y0,x1,y1=wood['samplePixels'];self.assertTrue(y0>=80 and x0>=20 and x1<=50)
  self.assertEqual(wood['sampleSha256'],hashlib.sha256(np.uint8(np.rint(rgb[y0:y1,x0:x1]*255)).tobytes()).hexdigest())
  self.assertIn('belongs-to-fabric',rejected[0]['reason'])
 def test_single_painted_wood_colour_is_not_second_guessed(self):
  from material_synthesis import validate_samples
  rgb=np.full((40,40,3),[.1,.2,.6],np.float32);alpha=np.ones((40,40),np.float32)
  samples=[dict(kind='wood',samplePixels=[],sampleSha256='',meanRgb=[.1,.2,.6],tileScaleMm=300,status='observed-interior-sample')]
  self.assertEqual(validate_samples(samples,rgb,alpha,[]),samples)
 def test_material_answer_is_not_truncated_at_the_default_limit(self):
  limits=[]
  class Analyzer:
   def __init__(self,*args,**kwargs):self.evidence=dict(model='verified-test-model')
   def __enter__(self):return self
   def __exit__(self,*args):pass
   def ask(self,images,prompt,schema,max_tokens=180):limits.append(max_tokens);return dict(materials=[])
  with tempfile.TemporaryDirectory() as temp:
   out=Path(temp);rgb=np.full((32,32,3),100,np.uint8);Image.fromarray(rgb).save(out/'source.png')
   rgba=np.dstack((rgb,np.full((32,32),255,np.uint8)))
   photo=dict(file='source.png',id='p',sha256=hashlib.sha256((out/'source.png').read_bytes()).hexdigest())
   with patch('quantized_photo.Analyzer',Analyzer),patch('photo_preparation.cutout',return_value=(Image.fromarray(rgba),{})):
    prepare(dict(source=dict(dimensions=dict(widthMm=1000))),dict(segmentationModelRoot=temp),out,photo,lambda _:None)
  self.assertGreaterEqual(limits[0],600)
class Families(unittest.TestCase):
 def sample(self,kind,rgb):return dict(kind=kind,samplePixels=[],sampleSha256='',meanRgb=list(rgb),tileScaleMm=200,status='observed-interior-sample')
 def test_one_surface_is_one_material(self):
  from material_synthesis import merge_same_colour
  kinds=lambda *rows:[s['kind'] for s in merge_same_colour([self.sample(*r) for r in rows],[])]
  self.assertEqual(kinds(('other',(.96,.96,.96)),('fabric',(.97,.97,.97))),['fabric'])          # a white mattress
  self.assertEqual(kinds(('wood',(.66,.61,.55)),('fabric',(.69,.64,.57))),['fabric'])            # a wood box drawn on beige cloth
  self.assertEqual(kinds(('wood',(.75,.63,.45)),('fabric',(.85,.84,.82))),['wood','fabric'])     # a chair with a cloth seat
  weak=dict(self.sample('other',(.83,.78,.73)),relabelled='x');strong=dict(self.sample('fabric',(.87,.85,.84)),samplePixels=[0,0,9,9])
  self.assertEqual([s['kind'] for s in merge_same_colour([weak,strong],[])],['fabric'])          # a colour-only leftover
 def test_doubtful_texels_follow_their_surroundings(self):
  from material_synthesis import settle_doubtful
  rng=np.random.default_rng(2);points=rng.uniform(0,100,(4000,3));points[:,2]=0;centres=np.array([[0.,0],[1,0]]);left=points[:,0]<50
  value=np.where(left,0,1.)[:,None]*np.array([[1.,0]]);odd=left&(points[:,0]>20)&(points[:,0]<30)&(points[:,1]>40)&(points[:,1]<50);value[odd]=[.52,0]
  distances=np.sum((value[:,None]-centres[None])**2,axis=2);labels=np.argmin(distances,1);self.assertEqual(labels[odd].mean(),1)
  settled=settle_doubtful(labels,distances,points,centres);self.assertEqual(settled[odd].mean(),0);self.assertTrue((settled[~odd]==labels[~odd]).all())
 def test_black_legs_are_found_but_shadow_is_not(self):
  from material_synthesis import add_dark_parts
  rgb=np.full((100,100,3),[.91,.85,.74],np.float32);fg=np.ones((100,100),bool);cream=[self.sample('fabric',(.91,.85,.74))]
  legs=rgb.copy();legs[60:,20:26]=[.05,.05,.05];self.assertEqual(len(add_dark_parts(cream,legs,fg,[])),2)
  shade=rgb.copy();shade[60:,20:26]=[.08,.04,.02];self.assertEqual(len(add_dark_parts(cream,shade,fg,[])),1)
  self.assertEqual(len(add_dark_parts([self.sample('other',(.2,.2,.2))],legs,fg,[])),1)
 def test_dark_region_with_the_same_hue_is_shadow(self):
  from material_synthesis import shadow_of
  wood=[self.sample('wood',(.79,.59,.35))]
  self.assertTrue(shadow_of([.17,.09,.02],wood));self.assertFalse(shadow_of([.21,.22,.23],wood));self.assertFalse(shadow_of([.40,.26,.15],wood))
if __name__=='__main__':unittest.main()
