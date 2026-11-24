from pathlib import Path
import sys,json,copy,unittest
from unittest.mock import patch
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'apps/ue/Tools'))
from reviewed_reconstruction import match,prepare_reviewed

class ReviewedTests(unittest.TestCase):
 def fixture(self):
  source=ROOT/'artifacts/sofa-reconstruction/generated-material-bound'
  return json.loads((source/'job.json').read_text(encoding='utf-8-sig')),json.loads((source/'photo-selection.json').read_text(encoding='utf-8'))['photos']
 def test_exact_photos_match_but_product_identity_alone_does_not(self):
  job,photos=self.fixture();self.assertIsNotNone(match(job,photos))
  changed=copy.deepcopy(photos)
  for p in changed:
   if p['id']=='f0c0691090a6c16dfe431da2ca80a353':p['sha256']='f'*64
  self.assertIsNone(match(job,changed));self.assertIsNone(match(job,[]))
  other=copy.deepcopy(job);other['source']['dimensions']['widthMm']+=1;self.assertIsNone(match(other,photos))
 def test_other_variant_never_downloads_reviewed_brown_photos(self):
  job,_=self.fixture();job['variantId']='unrelated';job['source']['variants'].append(dict(id='unrelated',imageUrl='other',images=[]))
  with patch('multiview_photos.download') as download:
   self.assertIsNone(prepare_reviewed(job,ROOT/'artifacts',lambda s:None));download.assert_not_called()

if __name__=='__main__':unittest.main()
