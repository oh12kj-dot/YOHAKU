from pathlib import Path
import sys,unittest,copy,hashlib,tempfile
ROOT=Path(__file__).resolve().parents[1]
sys.path[:0]=[str(ROOT/'tools'),str(ROOT/'apps/ue/Tools'),str(ROOT/'local-runtime/python_packages'),str(ROOT/'local-runtime/triposr_packages')]
import numpy as np
from surface_detail import separate_color,sample_nonperiodic,microsurface,verified_patches,color_variants
from upholstery_reconstruction import validate_recipe,deform
from test_upholstery_reconstruction import recipe

class DetailTests(unittest.TestCase):
 def test_lattice_preserves_edges_and_changes_only_observed_face(self):
  r=recipe();p=r['parts'][0];p['deformationLattice']=dict(surface='top',offsetsMm=[[0,0,0],[0,5,0],[0,0,0]],sourceId='photo',sourceSha256='a'*64)
  validate_recipe(r,{'photo':'a'*64});points=np.array([[0,0,20],[100,0,20],[0,0,-20]],float)
  np.testing.assert_allclose(deform(points,p)[:,2],[45,40,0])
  for change in ['edge','nan','provenance','slope']:
   bad=copy.deepcopy(r);l=bad['parts'][0]['deformationLattice']
   if change=='edge':l['offsetsMm'][0][0]=1
   elif change=='nan':l['offsetsMm'][1][1]=float('nan')
   elif change=='provenance':l['sourceSha256']='b'*64
   else:l['offsetsMm'][1][1]=18;bad['parts'][0]['sizeMm']=[20,20,40]
   with self.assertRaises(ValueError):validate_recipe(bad,{'photo':'a'*64})
 def test_variable_seam_termination_is_not_a_constant_groove(self):
  r=recipe();p=r['parts'][0];p['seams']=[dict(surface='top',points=[[-.8,0],[.8,0]],depthMm=3,widthMm=3,pipingRadiusMm=0,sourceId='photo',sourceSha256='a'*64,depthProfileMm=[[0,1],[.5,3],[1,1]],endFadeMm=10)]
  validate_recipe(r,{'photo':'a'*64});points=np.array([[-80,0,20],[0,0,20],[80,0,20]],float)
  np.testing.assert_allclose(deform(points,p)[:,2],[40,37,40])
  p['seams'][0]['depthProfileMm'][1][0]=1.2
  with self.assertRaises(ValueError):validate_recipe(r,{'photo':'a'*64})
 def test_material_removes_repeating_low_frequency_but_keeps_fine_grain(self):
  y,x=np.mgrid[:128,:128];tile=np.broadcast_to((.5+.15*np.sin(2*np.pi*x/128)+.03*np.sin(2*np.pi*x/4))[:,:,None],(128,128,3)).copy()
  separated=separate_color(tile);low=lambda a:abs(np.fft.rfft(a[64,:,0]-.5))[1]
  self.assertLess(low(separated),low(tile)*.3);self.assertGreater(np.std(separated),.015)
  coords=np.column_stack([np.linspace(0,1400,1000),np.full(1000,123.)]);value=sample_nonperiodic(separated,coords,350.)
  self.assertLess(np.max(abs(np.diff(value[:,0]))),.15)
  a=sample_nonperiodic(separated,coords,350.);b=sample_nonperiodic(separated,coords+[350,0],350.)
  self.assertGreater(np.mean(abs(a-b)),.005)
 def test_microsurface_is_unit_normal_and_independent_of_albedo_offset(self):
  ref=np.random.default_rng(3).random((90,90,3))*.1+.4
  n,r=microsurface(ref);n2,r2=microsurface(ref+.2)
  np.testing.assert_allclose(np.linalg.norm(n*2-1,axis=2),1,atol=1e-6)
  np.testing.assert_allclose(r,r2);self.assertLess(np.mean(abs(n-n2)),1e-5)
  self.assertGreater(np.std(n[:,:,:2]),.015);self.assertGreater(np.std(r),.015)
 def test_multiple_verified_patches_reject_changed_roi_and_preserve_direction(self):
  from PIL import Image
  folder=tempfile.TemporaryDirectory();self.addCleanup(folder.cleanup);source=Path(folder.name)
  material=dict(sources=[],materialPatches=[])
  plan=dict(analysis=dict(surfaceEvidence=material))
  yy,xx=np.mgrid[:72,:72];box=[4,5,68,69]
  for i in range(2):
   pixels=np.uint8(np.broadcast_to((125+18*np.sin(xx*.8+i)+8*np.cos(yy*1.4))[:,:,None],(72,72,3)))
   ident=f'photo-{i}';path=source/(ident+'.png');Image.fromarray(pixels).save(path)
   digest=hashlib.sha256(path.read_bytes()).hexdigest()
   material['sources'].append(dict(id=ident,file=path.name,sha256=digest))
   material['materialPatches'].append(dict(sourceId=ident,sourceSha256=digest,status='agent-verified-material-interior',
      roiPixels=box.copy(),sampleSha256=hashlib.sha256(pixels[5:69,4:68].tobytes()).hexdigest()))
  patches=verified_patches(source,plan);self.assertEqual(len(patches),2)
  y,x=np.mgrid[:512,:512];tile=np.broadcast_to((.5+.04*np.sin(x*.9)+.02*np.cos(y*.7))[:,:,None],(512,512,3)).copy()
  variants=color_variants(tile,patches);self.assertEqual(len(variants),1)
  np.testing.assert_allclose(np.mean(variants[0],axis=(0,1)),np.mean(separate_color(tile),axis=(0,1)),atol=.002)
  np.testing.assert_allclose(np.std(variants[0],axis=(0,1)),np.std(separate_color(tile),axis=(0,1)),rtol=.02)
  np.testing.assert_allclose(variants[0],color_variants(tile,list(reversed(patches)))[0])
  changed=copy.deepcopy(plan);changed['analysis']['surfaceEvidence']['materialPatches'][1]['roiPixels'][0]+=1
  with self.assertRaises(ValueError):verified_patches(source,changed)
  coords=np.column_stack([np.linspace(0,700,2000),np.full(2000,10.)]);sample=sample_nonperiodic(variants,coords,350)
  self.assertTrue(np.isfinite(sample).all());self.assertGreater(np.std(sample),.005)

if __name__=='__main__':unittest.main()
