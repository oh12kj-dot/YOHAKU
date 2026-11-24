"""Contract checks independent of generated meshes, plus reproducible fixture generation."""
from pathlib import Path
import os,sys,json,unittest,hashlib
root=Path(__file__).resolve().parents[1]
profile=json.loads((Path(os.environ['LOCALAPPDATA'])/'Yohaku/LocalGeneration/runtime.json').read_text(encoding='utf-8-sig'))
sys.path.insert(0,profile['triposrPackages']);sys.path.insert(0,str(root/'apps/ue/Tools'))
import numpy as np,trimesh
from porto_reconstruction import geometry,supports,reconstruct

class PortoContract(unittest.TestCase):
 def test_flat_closed_components_and_dimensions(self):
  v,f,uv,parts=geometry()
  np.testing.assert_allclose(v.min(axis=0),[-500,-375,0],atol=.0001)
  np.testing.assert_allclose(v.max(axis=0),[500,375,720],atol=.0001)
  self.assertEqual([p['name'] for p in parts],['top','cylinder','panel'])
  for part in parts:
   a,b=part['vertices'];c,d=part['faces'];mesh=trimesh.Trimesh(v[a:b],f[c:d]-a,process=True)
   self.assertTrue(mesh.is_watertight);self.assertTrue(mesh.is_winding_consistent);self.assertGreater(mesh.volume,0)
   self.assertTrue((mesh.area_faces>1e-6).all())
  top=v[slice(*parts[0]['vertices'])]
  self.assertEqual(top[:,2].max(),720)
  self.assertTrue((top[top[:,2]>718.5,2]==720).all())
  for part in parts[1:]:
   support=v[slice(*part['vertices'])]
   self.assertEqual(support[:,2].min(),0);self.assertEqual(support[:,2].max(),690)
  self.assertTrue(np.isfinite(uv).all());self.assertTrue((np.array(uv)>=0).all());self.assertTrue((np.array(uv)<=1).all())
 def test_identity_and_boundary(self):
  job=json.loads((root/'artifacts/generation-status-fix/full-worker/job.json').read_text(encoding='utf-8-sig'))
  source=job['source'];variant=source['variants'][0]
  self.assertTrue(supports(source,variant))
  self.assertFalse(supports(dict(source,productId='118523'),variant))
  self.assertFalse(supports(dict(source,dimensions=dict(source['dimensions'],widthMm=1550)),variant))
  self.assertFalse(supports(source,dict(variant,id='unknown')))
 def test_variant_fixtures(self):
  job=json.loads((root/'artifacts/generation-status-fix/full-worker/job.json').read_text(encoding='utf-8-sig'))
  for variant,photo in [('23834',root/'artifacts/generation-status-fix/source-natural.jpg'),('23835',root/'artifacts/table-quality/references/202411071746281098.jpg')]:
   out=root/'artifacts/table-quality/fixtures'/variant;out.mkdir(parents=True,exist_ok=True)
   (out/'source-image.bin').write_bytes(photo.read_bytes())
   current=dict(job,variantId=variant,assetId='study-analytic-'+hashlib.sha256((root/'apps/ue/Tools/porto_reconstruction.py').read_bytes()+variant.encode()).hexdigest()[:32])
   reconstruct(current,profile,out,lambda text:None)
   m=json.loads((out/'manifest.json').read_text(encoding='utf-8'))
   self.assertEqual(m['version'],3);self.assertNotIn('checkpointHash',m)
   self.assertEqual(m['generator']['name'],'PhotoGuidedAnalytic')
   self.assertEqual(m['imageHash'],hashlib.sha256(photo.read_bytes()).hexdigest())
   from PIL import Image
   self.assertEqual(np.asarray(Image.open(out/'metallic.png')).max(),0)

if __name__=='__main__':unittest.main()
