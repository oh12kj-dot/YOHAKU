from pathlib import Path
import hashlib,json,sys,tempfile,unittest
root=Path(__file__).resolve().parents[1]
import numpy as np
from PIL import Image
import furniture_profile as FP
import _testboot  # shared sys.path setup (tools/_testboot.py)

def quad(x0,x1,u0,u1):
    v=[[x0,0,0],[x1,0,0],[x1,0,400],[x0,0,400]];uv=[[u0,1],[u1,1],[u1,0],[u0,0]];return v,uv
def photo_model(parent,mid,name,size,parts,left=(200,30,30),right=(30,30,200),metal_right=True,source=None):
    """A synthetic photo model: two equal quads, the left one coloured `left`, the right one `right` (and metallic)."""
    folder=Path(parent)/mid;folder.mkdir(parents=True)
    a,ua=quad(-500,0,0,.5);b,ub=quad(0,500,.5,1)
    mesh=dict(version=2,units='mm-x-depth-height',vertices=a+b,triangles=[0,1,2,0,2,3,4,5,6,4,6,7],uvs=ua+ub,colors=[[1,1,1]]*8)
    (folder/'mesh.json').write_text(json.dumps(mesh))
    base=np.zeros((8,8,3),np.uint8);base[:,:4]=left;base[:,4:]=right;Image.fromarray(base).save(folder/'base-color.png')
    met=np.zeros((8,8,3),np.uint8)
    if metal_right:met[:,4:]=255
    Image.fromarray(met).save(folder/'metallic.png');Image.fromarray(base).save(folder/'source-image.bin',format='PNG')
    manifest=dict(format='yohaku-generated-study',name='Yohaku '+name,source=dict(name=name,**(source or {})),sizeMm=size,coordinates=FP.COORDINATES,parts=parts,
        materials=dict(baseColor=dict(file='base-color.png'),metallic=dict(file='metallic.png')))
    (folder/'manifest.json').write_text(json.dumps(manifest));return folder
def leg_parts(w,d,h):  # four corner legs reaching the floor plus a top board
    s=40;xs=[-w/2+s/2,w/2-s/2];ys=[-d/2+s/2,d/2-s/2]
    return [dict(center=[x,y,(h-30)/2],size=[s,s,h-30]) for x in xs for y in ys]+[dict(center=[0,0,h-15],size=[w,d,30])]
def solid_part(w,d,h):return [dict(center=[0,0,h/2],size=[w,d,h])]
def text_model(parent,prompt,name,size,parts):
    p=Path(parent)/('text-v2-'+hashlib.sha256(prompt.encode()).hexdigest()+'.json')
    p.write_text(json.dumps(dict(format='yohaku-text-geometry',version=2,prompt=prompt,recipe=dict(supported=True,name=name,sizeMm=size,parts=parts)),ensure_ascii=False),encoding='utf-8');return p
def tpart(role,material,center,size):return dict(role=role,material=material,center=center,size=size,shape='box',rotation=[0,0,0])
def snapshot(folder):return {str(p.relative_to(folder)):p.read_bytes() for p in Path(folder).rglob('*') if p.is_file()}

class Names(unittest.TestCase):
    def test_keywords(self):
        for name,expected in [('DEMI(デミ) TVボード W1400','tv_board'),('greeniche original furniture AV Board 12','tv_board'),('nora. LINDT DINING BOARD','cabinet'),
            ('SALA Side Board 117','cabinet'),('USM Haller Sideboard','cabinet'),('Kartell LUNAM ARMCHAIR','armchair'),('PSF SOFA 2P','sofa'),
            ('KAINO(カイノ) チェア グレージュ','chair'),('ADDAY(アディ) ベッド ロータイプ','bed'),('ベッドサイドテーブル','side_table'),
            ('Coccole DINING TABLE','dining_table'),('オフィスチェア','chair'),('スツール','stool'),('ローテーブル','coffee_table'),('ワードローブ','wardrobe'),
            ('オープンシェルフ','open_shelf'),('観葉植物','plant'),('細めの冷蔵庫','appliance'),('55インチの有機ELテレビ','tv'),('テレビ台','tv_board'),('Smart TV 50','tv')]:
            self.assertEqual(FP.classify_name(name),expected,name)
    def test_unknown_is_none_and_bed_does_not_match_inside_a_word(self):
        self.assertIsNone(FP.classify_name('mystery object'));self.assertIsNone(FP.classify_name('embedded thing'))
    def test_names_that_were_misread_before_rules_version_2(self):
        # each of these was read wrongly by the version 1 rules (2026-12-13 review, item 2)
        for name,expected in [('デスクライト','lamp'),('LEDデスクライト ホワイト','lamp'),('テーブルランプ','lamp'),('ベッドサイドランプ','lamp'),
            ('フロアランプ','lamp'),('ペンダントライト','lamp'),('Table lamp','lamp'),('Desk lamp','lamp'),
            ('キッチンボード','cabinet'),('キッチンカウンター','cabinet'),('食器棚','cabinet'),('レンジ台','cabinet'),('下駄箱','cabinet'),('シューズボックス','cabinet'),
            ('ハンガーラック','wardrobe'),('TVスタンド','tv_board'),('テレビスタンド WALL','tv_board'),
            ('ラグ ライトベージュ','rug'),('冷蔵庫 ライトグレー','appliance'),('フロアクッション ライトグレー',None),('ソファ ライトグレー','sofa'),
            ('Rug light grey','rug'),('ダイニングベンチ','stool'),('ちゃぶ台','coffee_table'),('座卓','coffee_table'),('ドレッサー','desk'),
            ('キッチンワゴン','side_table'),('スタンドライト','lamp'),('ライト','lamp'),('ベッドサイドテーブル','side_table'),('ベッド','bed'),('学習机','desk')]:
            self.assertEqual(FP.classify_name(name),expected,name)
    def test_bare_table_is_split_by_size(self):
        self.assertEqual(FP.classify_name('HALF ROUND TABLE',[1000,800,720]),'dining_table')
        self.assertEqual(FP.classify_name('Round table',[800,800,400]),'coffee_table')
        self.assertEqual(FP.classify_name('Round table',[450,450,550]),'side_table')

class Colours(unittest.TestCase):
    def test_two_known_halves(self):
        with tempfile.TemporaryDirectory() as d:
            entry=FP.build_photo(photo_model(d,'study-mv-a','ソファ',[1000,400,400],solid_part(1000,400,400)))
        c=entry['colours'];self.assertEqual(len(c),2)
        red,blue=sorted(c,key=lambda x:x['lab'][1],reverse=True)
        self.assertAlmostEqual(red['share'],.5,places=2);self.assertAlmostEqual(blue['share'],.5,places=2)
        np.testing.assert_allclose(red['lab'],FP.srgb_to_lab([200,30,30]),atol=3);np.testing.assert_allclose(blue['lab'],FP.srgb_to_lab([30,30,200]),atol=3)
        self.assertEqual(red['hex'],'#c81e1e');self.assertEqual(blue['hex'],'#1e1ec8')
        self.assertFalse(red['metal']);self.assertTrue(blue['metal'])
    def test_small_colour_below_five_percent_is_dropped(self):
        lab=FP.srgb_to_lab(np.array([[200,30,30],[30,30,200]]));c=FP.cluster_colours(lab,[.97,.03],[0,0])
        self.assertEqual(len(c),1);self.assertAlmostEqual(c[0]['share'],1.)
    def test_at_most_four_and_shares_sum_to_one(self):
        rgb=np.array([[255,0,0],[0,255,0],[0,0,255],[255,255,0],[0,255,255],[255,0,255]]);c=FP.cluster_colours(FP.srgb_to_lab(rgb),np.ones(6),np.zeros(6))
        self.assertLessEqual(len(c),4);self.assertAlmostEqual(sum(x['share'] for x in c),1,places=3)
    def test_near_identical_halves_are_one_colour(self):
        with tempfile.TemporaryDirectory() as d:
            c=FP.build_photo(photo_model(d,'study-mv-a','棚',[1000,400,400],solid_part(1000,400,400),left=(90,90,90),right=(92,90,90),metal_right=False))['colours']
        self.assertEqual(len(c),1);self.assertFalse(c[0]['metal'])

class Photo(unittest.TestCase):
    def test_desk_with_legs_vs_solid_box(self):
        with tempfile.TemporaryDirectory() as d:
            desk=FP.build_photo(photo_model(d,'study-mv-a','ダイニングテーブル',[1200,700,720],leg_parts(1200,700,720)))
            box=FP.build_photo(photo_model(d,'study-mv-b','ソファ',[1500,870,820],solid_part(1500,870,820)))
        self.assertTrue(desk['hasLegs']);self.assertFalse(box['hasLegs'])
        self.assertEqual((desk['category'],desk['placement'],desk['front'],desk['sources']['category']),('dining_table','free','+y','name'))
        self.assertEqual((box['category'],box['placement']),('sofa','either'))
        self.assertEqual(box['sources'],dict(category='name',tastes='none',colours='texture',materials='colour'));self.assertNotIn('materialParts',box);self.assertEqual(box['tastes'],[])
    def test_wall_categories_and_unknown_name(self):
        with tempfile.TemporaryDirectory() as d:
            tv=FP.build_photo(photo_model(d,'study-mv-a','TVボード',[1400,420,480],solid_part(1400,420,480)))
            x=FP.build_photo(photo_model(d,'study-mv-b','謎の物体',[500,500,500],solid_part(500,500,500)))
        self.assertEqual((tv['category'],tv['placement']),('tv_board','wall'));self.assertEqual((x['category'],x['sources']['category']),('other','name'))
    def test_ai_answer_fills_unknown_category_materials_and_tastes(self):
        answer=dict(category='lamp',material_main='metal',material_second='none',taste_main='industrial',taste_main_confidence=.8,taste_second='none',taste_second_confidence=0)
        with tempfile.TemporaryDirectory() as d:
            e=FP.build_photo(photo_model(d,'study-mv-a','謎の物体',[500,500,500],solid_part(500,500,500)),lambda image,name:answer)
        self.assertEqual((e['category'],e['sources']['category'],e['materials'],e['tastes'],e['sources']['tastes']),('lamp','ai',['metal'],[dict(name='industrial',confidence=.8)],'ai'))
    def test_wrong_coordinate_system_is_rejected(self):
        with tempfile.TemporaryDirectory() as d:
            folder=photo_model(d,'study-mv-a','ソファ',[1000,400,400],solid_part(1000,400,400))
            m=json.loads((folder/'manifest.json').read_text());m['coordinates']='other';(folder/'manifest.json').write_text(json.dumps(m))
            with self.assertRaises(ValueError):FP.build_photo(folder)

class PageMaterials(unittest.TestCase):
    """ADR-044 section 10: materials from the product page's own material field."""
    def test_word_table(self):
        for text,expected in [('ポリエステル（撥水加工）','fabric'),('アイアン','metal'),('オーク無垢材（ウレタン樹脂塗装）','wood'),('ガラス','glass'),('強化紙','other'),
            ('プリント紙','other'),('レザー調','leather'),('合成皮革','leather'),('PVCレザー','leather'),('本革','leather'),('牛革','leather'),
            ('レザー調のファブリック','leather'),('大理石','stone'),('セラミック','stone'),('ポリプロピレン','plastic'),('ABS樹脂','plastic'),('メラミン','plastic'),
            ('ステンレス','metal'),('アッシュ突板','wood'),('ラバーウッド','wood'),('竹','wood'),('真鍮','metal'),('ウール','fabric'),('アクリル','fabric')]:
            self.assertEqual(FP.material_of(text),expected,text)
        for text in ['ウレタン','選択可','モイス','']:self.assertIsNone(FP.material_of(text),text)
    def test_parts_are_split_at_the_colon_and_unknown_words_are_skipped(self):
        materials,parts=FP.page_materials('張地：ポリエステル（撥水加工）\nフレーム：アイアン\n中材：ウレタン')
        self.assertEqual(materials,['fabric','metal'])
        self.assertEqual(parts,[dict(part='張地',material='fabric',text='ポリエステル（撥水加工）'),dict(part='フレーム',material='metal',text='アイアン')])
    def test_one_part_with_two_materials_and_a_part_with_commas(self):
        materials,parts=FP.page_materials('前板：ベリーゼ材（ウレタン塗装）、ガラス\n前板、棚板：強化紙\nオーク材')
        self.assertEqual(materials,['wood','glass','other'])
        self.assertEqual(parts,[dict(part='前板',material='wood',text='ベリーゼ材（ウレタン塗装）'),dict(part='前板',material='glass',text='ガラス'),
            dict(part='前板、棚板',material='other',text='強化紙'),dict(part='',material='wood',text='オーク材')])
    def test_none_when_nothing_maps_and_at_most_twelve_parts(self):
        self.assertEqual(FP.page_materials('選択可\nウレタン'),([],[]));self.assertEqual(FP.page_materials(''),([],[]));self.assertEqual(FP.page_materials(None),([],[]))
        _,parts=FP.page_materials('\n'.join(f'部品{i}：アイアン' for i in range(30)));self.assertEqual(len(parts),12)
    def test_record_text_wins_then_saved_product_then_the_old_ways(self):
        saved={'106294':'天板：ガラス'}
        with tempfile.TemporaryDirectory() as d:
            own=FP.build_photo(photo_model(d,'study-mv-a','ソファ',[1000,400,400],solid_part(1000,400,400),source=dict(productId='106294',materialText='張地：ポリエステル\nフレーム：アイアン')),None,saved)
            fallback=FP.build_photo(photo_model(d,'study-mv-b','ソファ',[1000,400,400],solid_part(1000,400,400),source=dict(productId='106294',materialText='')),None,saved)
            old=FP.build_photo(photo_model(d,'study-mv-c','ソファ',[1000,400,400],solid_part(1000,400,400),source=dict(productId='999')),None,saved)
            noids=FP.build_photo(photo_model(d,'study-mv-d','ソファ',[1000,400,400],solid_part(1000,400,400)))
        self.assertEqual((own['materials'],own['sources']['materials'],[x['part'] for x in own['materialParts']]),(['fabric','metal'],'page',['張地','フレーム']))
        self.assertEqual((fallback['materials'],fallback['sources']['materials']),(['glass'],'page'))
        self.assertEqual((old['materials'],old['sources']['materials'],'materialParts' in old),(['metal'],'colour',False))
        self.assertEqual(noids['sources']['materials'],'colour')
    def test_page_wins_over_the_ai_answer_for_materials_but_not_tastes(self):
        answer=dict(category='lamp',material_main='metal',material_second='none',taste_main='industrial',taste_main_confidence=.8,taste_second='none',taste_second_confidence=0)
        with tempfile.TemporaryDirectory() as d:
            e=FP.build_photo(photo_model(d,'study-mv-a','ソファ',[1000,400,400],solid_part(1000,400,400),source=dict(materialText='張地：レザー調')),lambda image,name:answer)
        self.assertEqual((e['materials'],e['sources']['materials'],e['sources']['tastes']),(['leather'],'page','ai'))
    def test_ai_materials_are_labelled_ai_and_text_models_text_recipe(self):
        answer=dict(category='lamp',material_main='metal',material_second='none',taste_main='industrial',taste_main_confidence=.8,taste_second='none',taste_second_confidence=0)
        with tempfile.TemporaryDirectory() as d:
            e=FP.build_photo(photo_model(d,'study-mv-a','謎の物体',[500,500,500],solid_part(500,500,500)),lambda image,name:answer)
            t=FP.build_text(text_model(d,'冷蔵庫','冷蔵庫',[550,577,1700],[tpart('body','white',[.5,.5,.5],[1,1,1])]))
        self.assertEqual(e['sources']['materials'],'ai');self.assertEqual(t['sources']['materials'],'text-recipe')
    def test_reading_the_saved_product_list(self):
        with tempfile.TemporaryDirectory() as d:
            f=Path(d)/'candidates.yohaku.json'
            rows=[dict(id='1',savedAt='2026-01-01T00:00:00Z',source=dict(productId='A',materialText='アイアン')),dict(id='2',savedAt='2026-02-01T00:00:00Z',source=dict(productId='A',materialText='ガラス')),
                dict(id='3',savedAt='2026-03-01T00:00:00Z',source=dict(productId='A',materialText='')),dict(id='4',savedAt='x',source=dict(productId='B')),dict(id='5')]
            f.write_text(json.dumps(dict(format='yohaku-product-candidates',version=1,entries=rows)),encoding='utf-8')
            self.assertEqual(FP.read_candidates(f),{'A':'ガラス'});self.assertEqual(FP.read_candidates(Path(d)/'missing.json'),{});f.write_text('{broken');self.assertEqual(FP.read_candidates(f),{})

class Text(unittest.TestCase):
    def test_table_and_appliance(self):
        with tempfile.TemporaryDirectory() as d:
            table=FP.build_text(text_model(d,'木のダイニングテーブル','木のダイニングテーブル',[1200,800,720],[
                tpart('top','wood',[.5,.5,.95],[1,1,.06]),tpart('leg','wood',[.05,.05,.45],[.05,.05,.9]),tpart('leg','wood',[.95,.95,.45],[.05,.05,.9])]))
            fridge=FP.build_text(text_model(d,'冷蔵庫','冷蔵庫',[550,577,1700],[tpart('body','white',[.5,.5,.5],[1,1,1]),tpart('door','white',[.5,.05,.5],[.9,.05,.9])]))
        self.assertEqual((table['category'],table['front'],table['hasLegs'],table['materials'],table['sources']['category']),('dining_table','-y',True,['wood'],'text-recipe'))
        self.assertEqual((fridge['category'],fridge['hasLegs'],fridge['tastes']),('appliance',False,[]))
        self.assertEqual(table['colours'][0]['hex'],'#a9784a')
    def test_role_fallback_when_name_is_unknown(self):
        with tempfile.TemporaryDirectory() as d:
            e=FP.build_text(text_model(d,'なにか','なにか',[500,500,850],[tpart('seat','wood',[.5,.5,.5],[1,1,.06]),tpart('backrest','wood',[.5,.95,.8],[1,.05,.4])]))
        self.assertEqual(e['category'],'chair')

class Driver(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory();self.addCleanup(self.tmp.cleanup);self.models=Path(self.tmp.name)/'Models';self.text=Path(self.tmp.name)/'Text'
        self.models.mkdir();self.text.mkdir()
        photo_model(self.models,'study-mv-a','ソファ',[1500,870,820],solid_part(1500,870,820));photo_model(self.models,'study-mv-b','デスク',[1200,600,720],leg_parts(1200,600,720))
        self.text_id=text_model(self.text,'冷蔵庫','冷蔵庫',[550,577,1700],[tpart('body','white',[.5,.5,.5],[1,1,1])]).stem
    def load(self):return json.loads((self.models/FP.OUTPUT_NAME).read_text(encoding='utf-8'))
    def test_writes_one_file_and_never_inside_a_model_folder(self):
        before=snapshot(self.models);r=FP.run(self.models,self.text,use_ai=False);after=snapshot(self.models)
        self.assertEqual(sorted(r['profiled']),sorted(['study-mv-a','study-mv-b',self.text_id]));self.assertEqual(r['failed'],{})
        self.assertEqual(set(after)-set(before),{FP.OUTPUT_NAME});self.assertEqual({k:v for k,v in after.items() if k!=FP.OUTPUT_NAME},before)
        doc=self.load();self.assertEqual(doc['schema'],1);self.assertEqual(len(doc['profiles']),3)
        self.assertEqual(doc['profiles']['study-mv-a']['versionHash'],hashlib.sha256((self.models/'study-mv-a/manifest.json').read_bytes()).hexdigest())
        self.assertEqual(doc['profiles'][self.text_id]['versionHash'],hashlib.sha256((self.text/(self.text_id+'.json')).read_bytes()).hexdigest())
        self.assertFalse(list(self.models.glob('*.tmp')))
    def test_one_broken_model_fails_alone(self):
        (self.models/'study-mv-a/mesh.json').write_text('{not json')
        r=FP.run(self.models,self.text,use_ai=False);self.assertEqual(list(r['failed']),['study-mv-a']);self.assertEqual(len(self.load()['profiles']),2)
    def test_user_values_survive_and_unchanged_models_are_kept(self):
        FP.run(self.models,self.text,use_ai=False);doc=self.load();doc['profiles']['study-mv-a']['user']={'category':'armchair'};(self.models/FP.OUTPUT_NAME).write_text(json.dumps(doc))
        r=FP.run(self.models,self.text,use_ai=False);self.assertEqual(r['profiled'],[]);self.assertEqual(len(r['kept']),3)
        m=json.loads((self.models/'study-mv-a/manifest.json').read_text());m['sizeMm']=[1600,870,820];(self.models/'study-mv-a/manifest.json').write_text(json.dumps(m))
        r=FP.run(self.models,self.text,use_ai=False);self.assertEqual(r['profiled'],['study-mv-a']);p=self.load()['profiles']['study-mv-a']
        self.assertEqual(p['user'],{'category':'armchair'});self.assertEqual(p['sizeMm'][0],1600.)
    def test_profiles_of_older_name_rules_are_rebuilt_and_keep_user_values(self):
        FP.run(self.models,self.text,use_ai=False);doc=self.load()
        self.assertEqual({p['rulesVersion'] for p in doc['profiles'].values()},{FP.RULES_VERSION})
        old=doc['profiles']['study-mv-a'];del old['rulesVersion'];old['category']='lamp';old['user']={'front':'-y'}   # as written by the version 1 rules
        (self.models/FP.OUTPUT_NAME).write_text(json.dumps(doc))
        r=FP.run(self.models,self.text,use_ai=False);self.assertEqual(r['profiled'],['study-mv-a'])
        p=self.load()['profiles']['study-mv-a'];self.assertEqual((p['category'],p['rulesVersion'],p['user']),('sofa',FP.RULES_VERSION,{'front':'-y'}))
        self.assertEqual(FP.run(self.models,self.text,use_ai=False)['profiled'],[])
    def test_only_touches_one_model(self):
        FP.run(self.models,self.text,use_ai=False);m=json.loads((self.models/'study-mv-b/manifest.json').read_text());m['sizeMm']=[1300,600,720];(self.models/'study-mv-b/manifest.json').write_text(json.dumps(m))
        r=FP.run(self.models,self.text,use_ai=False,only='study-mv-a');self.assertEqual(r['profiled'],[]);self.assertEqual(self.load()['profiles']['study-mv-b']['sizeMm'][0],1200.)
    def test_force_rebuilds_unchanged_models_and_keeps_user_values(self):
        FP.run(self.models,self.text,use_ai=False);doc=self.load();doc['profiles']['study-mv-a']['user']={'category':'armchair'};(self.models/FP.OUTPUT_NAME).write_text(json.dumps(doc))
        r=FP.run(self.models,self.text,use_ai=False,only='study-mv-a',force=True);self.assertEqual(r['profiled'],['study-mv-a'])
        self.assertEqual(self.load()['profiles']['study-mv-a']['user'],{'category':'armchair'});self.assertEqual(len(self.load()['profiles']),3)
    def test_saved_product_text_updates_a_kept_profile_and_never_touches_the_inputs(self):
        FP.run(self.models,self.text,use_ai=False)
        self.assertEqual(self.load()['profiles']['study-mv-a']['sources']['materials'],'colour')
        m=json.loads((self.models/'study-mv-a/manifest.json').read_text());m['source']['productId']='106294';(self.models/'study-mv-a/manifest.json').write_text(json.dumps(m))
        cand=Path(self.tmp.name)/'candidates.yohaku.json'
        cand.write_text(json.dumps(dict(format='yohaku-product-candidates',version=1,entries=[dict(id='1',savedAt='2026-01-01T00:00:00Z',source=dict(productId='106294',materialText='張地：ポリエステル'))])),encoding='utf-8')
        FP.run(self.models,self.text,use_ai=False)   # the manifest changed, so it is rebuilt anyway; start from a clean state
        r=FP.run(self.models,self.text,use_ai=False,candidates_path=cand)
        self.assertEqual(r['profiled'],['study-mv-a'])
        p=self.load()['profiles']['study-mv-a'];self.assertEqual((p['materials'],p['sources']['materials']),(['fabric'],'page'))
        before=snapshot(self.models)|snapshot(cand.parent);r=FP.run(self.models,self.text,use_ai=False,candidates_path=cand)
        self.assertEqual(r['profiled'],[]);self.assertEqual(snapshot(self.models)|snapshot(cand.parent),before)   # stable once written
    def test_candidates_file_missing_is_not_an_error(self):
        r=FP.run(self.models,self.text,use_ai=False,candidates_path=Path(self.tmp.name)/'nope.json');self.assertEqual(r['failed'],{});self.assertEqual(len(r['profiled']),3)
    def test_missing_lock_means_ai_is_possible(self):self.assertFalse(FP.app_holds_lock(self.models))

if __name__=='__main__':unittest.main()
