"""Negative/boundary checks for official research; no network requests in these tests."""
import sys,unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'apps/ue/Tools'))
from official_research import parse,research

SOURCE={'productId':'106294','name':'JOURNAL STANDARD FURNITURE PSF SOFA 2P',
        'dimensions':{'widthMm':1500,'depthMm':870,'heightMm':820}}
URL='https://online.parco.jp/shop/g/gP009802-00990/'
def record(size='幅150 奥行87 高さ82 座面高41 cm',title='PSF SOFA 2SEATER BLUE GRAY'):
    return {'url':URL,'httpStatus':200,'bodyUtf8':f'<h1>{title}</h1>JOURNAL STANDARD FURNITURE 直営店<br>【本体サイズ】{size}<br>【梱包サイズ】幅152 奥行89 高さ56 cm<br>【素材】ファブリック：ポリエステル フレーム：アイアン<br>'}

class OfficialResearchContract(unittest.TestCase):
    def test_explicit_dimensions_and_variant(self):
        result=parse(record(),'blue-gray',[1500,870,820])
        self.assertEqual(result['status'],'corroborated')
        self.assertEqual(result['dimensions']['sizeMm'],[1500,870,820])
        self.assertEqual(result['materials']['upholstery'],'polyester')
    def test_no_unit_inference_from_package(self):
        result=parse(record('幅150 奥行87 高さ82 座面高41'),'blue-gray',[1500,870,820])
        self.assertEqual(result['status'],'unit-review-required')
        self.assertIsNone(result['dimensions']['sizeMm'])
    def test_variant_does_not_transfer(self):
        self.assertEqual(parse(record(),'brown',[1500,870,820])['status'],'variant-review-required')
    def test_conflict_held(self):
        self.assertEqual(parse(record('幅150 奥行88 高さ82 cm'),'blue-gray',[1500,870,820])['status'],'conflict')
    def test_wrong_model_rejected(self):
        self.assertIsNone(parse(record(title='PSF SOFA 3SEATER'),'blue-gray',[1500,870,820]))
    def test_millimeters(self):
        self.assertEqual(parse(record('幅1500 奥行870 高さ820 mm'),'blue-gray',[1500,870,820])['status'],'corroborated')
    def test_unsupported_has_no_network(self):
        source=dict(SOURCE,productId='999')
        def fail(url):raise AssertionError('network should not be used')
        self.assertEqual(research(source,'ブラウン',fail)['status'],'unsupported')
    def test_denial_fallback_remains_unverified(self):
        def fetch(url):return {'url':url,'httpStatus':403} if 'baycrews.jp' in url else record('幅150 奥行87 高さ82')
        result=research(SOURCE,'ブルーグレー',fetch)
        self.assertEqual(result['status'],'unit-review-required')
        self.assertEqual(len(result['sources']),2)
    def test_no_authority_no_promotion(self):
        data=record();data['bodyUtf8']=data['bodyUtf8'].replace('直営店','')
        self.assertIsNone(parse(data,'blue-gray',[1500,870,820]))

if __name__=='__main__':unittest.main()
