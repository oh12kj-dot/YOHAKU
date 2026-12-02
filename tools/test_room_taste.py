from pathlib import Path
import json,sys,tempfile,unittest
root=Path(__file__).resolve().parents[1]
sys.path[:0]=[str(root/'apps/ue/Tools'),str(root/'local-runtime/triposr_packages'),str(root/'local-runtime/python_packages')]
import numpy as np
from PIL import Image
import room_taste as RT

# Only synthetic pictures made here are used: never a photo of the user's.
def picture(path,columns,size=(60,40)):
    """A picture made of vertical bands: columns = [(fraction of the width, (r,g,b))]."""
    w,h=size;data=np.zeros((h,w,3),np.uint8);x=0
    for i,(fraction,colour) in enumerate(columns):
        end=w if i==len(columns)-1 else x+int(round(w*fraction));data[:,x:end]=colour;x=end
    Image.fromarray(data).save(path);return Path(path)

class Colours(unittest.TestCase):
    def test_two_known_halves(self):
        with tempfile.TemporaryDirectory() as d:
            result=RT.read_photo(picture(Path(d)/'a.png',[(.5,(200,30,30)),(.5,(30,30,200))]))
        self.assertTrue(result['ok']);c=result['colours'];self.assertEqual(len(c),2)
        self.assertEqual({x['hex'] for x in c},{'#c81e1e','#1e1ec8'})
        for x in c:self.assertAlmostEqual(x['share'],.5,places=3)
        lab=RT.srgb_to_lab([[200,30,30],[30,30,200]])
        self.assertAlmostEqual(result['lightness'],float(lab[:,0].mean())/100.,places=2)
        self.assertAlmostEqual(result['saturation'],float(np.mean(np.minimum(1.,np.hypot(lab[:,1],lab[:,2])/80.))),places=2)
    def test_three_colours_with_their_shares(self):
        with tempfile.TemporaryDirectory() as d:
            c=RT.read_photo(picture(Path(d)/'a.png',[(.6,(235,225,205)),(.3,(140,100,60)),(.1,(40,60,120))],size=(100,40)))['colours']
        self.assertEqual([x['hex'] for x in c],['#ebe1cd','#8c643c','#283c78'])
        for x,expected in zip(c,[.6,.3,.1]):self.assertAlmostEqual(x['share'],expected,delta=.02)
    def test_white_picture_is_one_unsaturated_light_colour(self):
        with tempfile.TemporaryDirectory() as d:
            r=RT.read_photo(picture(Path(d)/'a.png',[(1,(255,255,255))]))
        self.assertEqual([x['hex'] for x in r['colours']],['#ffffff']);self.assertAlmostEqual(r['lightness'],1.,places=2);self.assertAlmostEqual(r['saturation'],0.,places=2)
    def test_dark_and_vivid_scale(self):
        with tempfile.TemporaryDirectory() as d:
            dark=RT.read_photo(picture(Path(d)/'a.png',[(1,(20,20,20))]));vivid=RT.read_photo(picture(Path(d)/'b.png',[(1,(230,20,20))]))
        self.assertLess(dark['lightness'],.15);self.assertLess(dark['saturation'],.05);self.assertGreater(vivid['saturation'],.9)
    def test_same_picture_same_answer(self):
        with tempfile.TemporaryDirectory() as d:
            p=picture(Path(d)/'a.png',[(.3,(200,30,30)),(.3,(30,200,30)),(.4,(30,30,200))])
            self.assertEqual(RT.read_photo(p),RT.read_photo(p))
    def test_a_broken_picture_is_reported_and_the_others_go_on(self):
        with tempfile.TemporaryDirectory() as d:
            bad=Path(d)/'bad.jpg';bad.write_bytes(b'not a picture');good=picture(Path(d)/'good.png',[(1,(10,200,10))])
            report=RT.run([bad,good],use_ai=False)
        self.assertFalse(report['photos'][0]['ok']);self.assertIn('error',report['photos'][0]);self.assertTrue(report['photos'][1]['ok'])

class Hash(unittest.TestCase):
    def test_only_the_file_name_is_hashed(self):
        with tempfile.TemporaryDirectory() as d:
            a=Path(d)/'one';b=Path(d)/'two';a.mkdir();b.mkdir()
            pa=picture(a/'room.png',[(1,(10,10,10))]);pb=picture(b/'room.png',[(1,(250,250,250))]);pc=picture(b/'other.png',[(1,(250,250,250))])
            self.assertEqual(RT.name_hash(pa),RT.name_hash(pb));self.assertNotEqual(RT.name_hash(pa),RT.name_hash(pc));self.assertEqual(len(RT.name_hash(pa)),64)

class Driver(unittest.TestCase):
    def test_no_ai_gives_colours_only_and_leaves_the_photos_alone(self):
        with tempfile.TemporaryDirectory() as d:
            photos=Path(d)/'photos';photos.mkdir();p=picture(photos/'room.png',[(.5,(200,30,30)),(.5,(30,30,200))]);before=p.read_bytes();out=Path(d)/'result'/'out.json'
            self.assertEqual(RT.main(['--photos',str(p),'--out',str(out),'--no-ai']),0)
            result=json.loads(out.read_text(encoding='utf-8'));self.assertEqual(p.read_bytes(),before);self.assertEqual([x.name for x in photos.iterdir()],['room.png'])
            self.assertEqual([x.name for x in out.parent.iterdir()],['out.json'])
        self.assertEqual(result['schema'],1);self.assertEqual(result['ai'],'off: --no-ai');one=result['photos'][0]
        self.assertTrue(one['ok']);self.assertEqual((one['tastes'],one['amount']),([],''));self.assertEqual(len(one['colours']),2);self.assertEqual(one['hash'],RT.name_hash('room.png'))
    def test_without_a_profile_the_ai_is_off(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(RT.run([picture(Path(d)/'a.png',[(1,(9,9,9))])])['ai'],'off: no --profile')
    def test_a_missing_profile_file_falls_back_to_colours(self):
        with tempfile.TemporaryDirectory() as d:
            report=RT.run([picture(Path(d)/'a.png',[(1,(9,9,9))])],profile=str(Path(d)/'missing.json'))
        self.assertTrue(report['ai'].startswith('off:'));self.assertTrue(report['photos'][0]['ok']);self.assertEqual(report['photos'][0]['tastes'],[])
    def test_one_to_six_photos(self):
        with tempfile.TemporaryDirectory() as d:
            p=picture(Path(d)/'a.png',[(1,(9,9,9))])
            with self.assertRaises(ValueError):RT.run([],use_ai=False)
            with self.assertRaises(ValueError):RT.run([p]*7,use_ai=False)
            self.assertEqual(len(RT.run([p]*6,use_ai=False)['photos']),6)

class Ai(unittest.TestCase):
    def test_answer_is_merged_with_the_colours(self):
        with tempfile.TemporaryDirectory() as d:
            p=picture(Path(d)/'a.png',[(1,(200,180,150))])
            weak=RT.read_photo(p,lambda image:dict(taste_main='scandinavian',taste_main_confidence=.8,taste_second='natural',taste_second_confidence=.3,amount='few'))
            strong=RT.read_photo(p,lambda image:dict(taste_main='modern',taste_main_confidence=.9,taste_second='minimal',taste_second_confidence=.6,amount='many'))
            same=RT.read_photo(p,lambda image:dict(taste_main='modern',taste_main_confidence=.9,taste_second='modern',taste_second_confidence=.9,amount='normal'))
            none=RT.read_photo(p,lambda image:dict(taste_main='classic',taste_main_confidence=.9,taste_second='none',taste_second_confidence=0,amount='normal'))
        self.assertEqual((weak['tastes'],weak['amount']),(['scandinavian'],'few'));self.assertEqual((strong['tastes'],strong['amount']),(['modern','minimal'],'many'))
        self.assertEqual(same['tastes'],['modern']);self.assertEqual(none['tastes'],['classic']);self.assertTrue(weak['ok'] and len(weak['colours'])==1)
    def test_a_failing_ai_keeps_the_colours(self):
        def fail(image):raise RuntimeError('no GPU')
        with tempfile.TemporaryDirectory() as d:
            r=RT.read_photo(picture(Path(d)/'a.png',[(1,(200,180,150))]),fail)
        self.assertTrue(r['ok']);self.assertEqual((r['tastes'],r['amount']),([],''));self.assertEqual(len(r['colours']),1)
    def test_the_tastes_are_the_words_of_the_furniture_information(self):
        import furniture_profile as FP
        self.assertEqual(RT.TASTES,FP.TASTES)

if __name__=='__main__':unittest.main()
