from pathlib import Path
import hashlib,json,os,sys,unittest
root=Path(__file__).resolve().parents[1]
store=Path(os.environ['LOCALAPPDATA'])/'Yohaku'
profile=json.loads((store/'LocalGeneration/runtime.json').read_text(encoding='utf-8-sig'))
sys.path[:0]=[profile['triposrPackages'],str(root/'apps/ue/Tools')]
import numpy as np,trimesh
from avboard_reconstruction import geometry,supports,reconstruct,PROFILE
old=store/'Models/study-triposr-5579963145319b26dd13ad9a48ecc8d8'
manifest=json.loads((old/'manifest.json').read_text(encoding='utf-8'))
variant=next(v for v in manifest['source']['variants'] if v['id']=='16357')

class AVContract(unittest.TestCase):
 def test_structural_geometry(self):
  v,f,uv,parts=geometry()
  np.testing.assert_allclose(v.min(0),[-600,-200,0]);np.testing.assert_allclose(v.max(0),[600,200,450])
  for p in parts:
   a,b=p['vertices'];c,d=p['faces'];m=trimesh.Trimesh(v[a:b],f[c:d]-a,process=True)
   self.assertTrue(m.is_watertight,p['name']);self.assertTrue(m.is_winding_consistent,p['name']);self.assertGreater(m.volume,0)
   self.assertTrue((m.area_faces>1e-6).all())
  # Trace a line through actual triangles, independent of component metadata.
  def hits(x,z,ystart=-250,yend=250):
   tri=v[f];a=tri[:,0];e1=tri[:,1]-a;e2=tri[:,2]-a;direction=np.array([0,1,0])
   h=np.cross(direction,e2);det=(e1*h).sum(1);valid=abs(det)>1e-9
   inv=np.divide(1,det,out=np.zeros_like(det),where=valid);s=np.array([x,ystart,z])-a
   u=inv*(s*h).sum(1);q=np.cross(s,e1);w=inv*(q*direction).sum(1);t=inv*(q*e2).sum(1)
   return int(np.sum(valid&(u>=0)&(w>=0)&(u+w<=1)&(t>=0)&(t<=yend-ystart)))
  self.assertEqual(hits(300,230),0,'lower right bay is open through back')
  self.assertEqual(hits(300,370),0,'upper right bay is open through back')
  self.assertEqual(hits(0,25),0,'space between legs remains empty')
  self.assertGreater(hits(-300,230),0,'left sliding door exists')
  self.assertEqual(hits(-300,230,-250,150),0,'no invented back panel')
  self.assertEqual(len([p for p in parts if p['name'].endswith('-leg')]),4)
  self.assertTrue(np.isfinite(uv).all());self.assertTrue(((uv>=0)&(uv<=1)).all())
 def test_profile_boundaries(self):
  s=manifest['source'];self.assertTrue(supports(s,variant))
  self.assertFalse(supports(dict(s,productId='other'),variant))
  self.assertFalse(supports(dict(s,dimensions=dict(widthMm=1201,depthMm=400,heightMm=450)),variant))
  self.assertFalse(supports(s,dict(variant,id='16356')))
  self.assertFalse(supports(s,dict(variant,imageUrl='https://example.com/a.jpg')))
 def test_generate_fixture_and_image_guard(self):
  out=root/'artifacts/av-quality/fixture';out.mkdir(parents=True,exist_ok=True)
  (out/'source-image.bin').write_bytes((old/'source-image.bin').read_bytes())
  job=dict(source=manifest['source'],variantId='16357',candidateId=manifest['candidateId'],seed=42,
    assetId='study-analytic-'+hashlib.sha256((root/'apps/ue/Tools/avboard_reconstruction.py').read_bytes()).hexdigest()[:32])
  reconstruct(job,profile,out,lambda _:None)
  result=json.loads((out/'manifest.json').read_text(encoding='utf-8'));self.assertEqual(result['generator']['sourceRevision'],PROFILE)
  (out/'job.json').write_text(json.dumps(job,ensure_ascii=False),encoding='utf-8')
  (out/'source-image.bin').write_bytes(b'changed')
  with self.assertRaisesRegex(AssertionError,'photograph changed'):reconstruct(job,profile,out,lambda _:None)
  (out/'source-image.bin').write_bytes((old/'source-image.bin').read_bytes())
if __name__=='__main__':unittest.main()
