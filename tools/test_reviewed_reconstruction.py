from pathlib import Path
import sys,json,copy,unittest,tempfile
from unittest.mock import patch
ROOT=Path(__file__).resolve().parents[1]
from reviewed_reconstruction import match,prepare_reviewed,sha
import _testboot  # shared sys.path setup (tools/_testboot.py)

class ReviewedTests(unittest.TestCase):
 def fixture(self):
  ident='study-mv-95e71e21fbd04eafbc780b6ece569649'
  tools=ROOT/'apps/ue/Tools'
  bundle=tools/'ReviewedModels'/ident
  graph=tools/'ReviewedReconstructions'/(ident+'.json')
  manifest=json.loads((bundle/'manifest.json').read_text(encoding='utf-8'))
  evidence=json.loads((bundle/'recipe.json').read_text(encoding='utf-8'))['texture']['synthesis']['plan']['analysis']['surfaceEvidence']
  photos={row['id']:row for row in evidence['sources']+manifest['inputs']['photos']}
  folder=tempfile.TemporaryDirectory();self.addCleanup(folder.cleanup)
  registry=Path(folder.name)
  (registry/graph.name).write_bytes(graph.read_bytes())
  (registry/'index.json').write_text(json.dumps(dict(entries=[
   dict(templateId=ident,manifestHash=sha(bundle/'manifest.json'),recipeHash=sha(graph))
  ])),encoding='utf-8')
  return dict(source=manifest['source'],variantId=manifest['variantId']), list(photos.values()), registry
 def test_exact_photos_match_but_product_identity_alone_does_not(self):
  job,photos,registry=self.fixture();self.assertIsNotNone(match(job,photos,registry))
  changed=copy.deepcopy(photos)
  changed[0]['sha256']='f'*64
  self.assertIsNone(match(job,changed,registry));self.assertIsNone(match(job,[],registry))
  other=copy.deepcopy(job);other['source']['dimensions']['widthMm']+=1;self.assertIsNone(match(other,photos,registry))
 def test_other_variant_never_downloads_reviewed_brown_photos(self):
  job,_,registry=self.fixture();job['variantId']='unrelated';job['source']['variants'].append(dict(id='unrelated',imageUrl='other',images=[]))
  with patch('multiview_photos.download') as download:
   with patch('reviewed_reconstruction.read', side_effect=lambda path:
      json.loads((registry/'index.json' if path.name=='index.json' else path).read_text(encoding='utf-8'))):
    self.assertIsNone(prepare_reviewed(job,registry,lambda s:None));download.assert_not_called()

if __name__=='__main__':unittest.main()
