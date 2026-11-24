"""ADR-039: other-angle photos, outline-relative registration limits, thin pattern sources, straight grain,
product-text material."""
from pathlib import Path
import sys,unittest
import numpy as np
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'apps/ue/Tools'));sys.path.append(str(root/'local-runtime/triposr_packages'))

class Evidence(unittest.TestCase):
 def test_iou_limit_relaxes_for_thin_outlines_only(self):
  from mesh_photo_camera import iou_floor
  box=np.zeros((192,192),bool);box[40:150,30:160]=True
  table=np.zeros((192,192),bool);table[60:66,20:172]=True
  for x in (25,70,120,165):table[66:150,x:x+5]=True
  self.assertGreater(iou_floor(box,.88),.86)
  self.assertLess(iou_floor(table,.88),.80);self.assertGreaterEqual(iou_floor(table,.88),.7)
 def test_thin_apron_is_a_valid_pattern_source(self):
  from material_synthesis import largest_rectangle
  mask=np.zeros((200,300),bool);mask[90:110,20:280]=True          # a 20-px apron strip
  x,y,hx,hy=largest_rectangle(mask,192)
  self.assertGreaterEqual(2*hx,200);self.assertTrue(mask[y-hy:y+hy,x-hx:x+hx].all())
  self.assertIsNone(largest_rectangle(np.zeros((50,50),bool),192))
 def test_straight_grain_keeps_lines_and_drops_blobs(self):
  from material_synthesis import straight_grain
  rows,cols=np.mgrid[:128,:128]
  lines=.5+.08*np.sin(cols*2*np.pi/9)                               # grain lines run along the rows axis
  blob=-.2*np.exp(-((rows-64)**2+(cols-64)**2)/(2*6.**2))
  patch=np.repeat((lines+blob)[:,:,None],3,axis=2)
  out=straight_grain(patch)[:,:,0]
  self.assertLess(abs(out[64,64]-out[10,64]),.08)                  # the dark blob is gone
  self.assertGreater(np.ptp(out[100,:]),.1)                          # the lines remain
 def test_photographed_grain_continues_past_a_photo_edge_on_the_same_surface(self):
  # ADR-040: a top photographed on x<0.5 only; grain lines run along x. Past the edge the mirrored photo detail
  # continues them; a perpendicular face beside it and texels beyond reach are left to synthesis.
  from material_synthesis import continue_detail
  ys,xs=np.mgrid[0:60,0:100]/100.
  top=np.column_stack([xs.ravel(),ys.ravel(),np.zeros(xs.size)])
  side=np.column_stack([np.full(600,1.0),np.repeat(np.arange(60)/100.,10),np.tile(np.arange(10)/100.,60)])
  points=np.vstack([top,side]);normals=np.vstack([np.tile([0,0,1.],(len(top),1)),np.tile([1,0,0.],(len(side),1))])
  parts=np.zeros(len(points),int)
  stripe=1+.2*np.sign(np.sin(points[:,1]*2*np.pi*10))                 # lines along x (vary with y)
  w=np.zeros((len(points),1));photo=(points[:,0]<.5)&(normals[:,2]>.5);w[photo]=1
  d=np.ones((len(points),3));d[photo]=stripe[photo,None]
  w2,d2=continue_detail(points,normals,parts,w,d)
  just_past=(np.abs(points[:,0]-.52)<.006)&(normals[:,2]>.5)
  self.assertTrue((w2[just_past,0]>.6).all())
  np.testing.assert_allclose(d2[just_past,0],stripe[just_past],atol=1e-6)  # the same line continues
  self.assertTrue((w2[normals[:,0]>.5,0]==0).all())                        # another surface: untouched
  self.assertTrue((w2[(points[:,0]>.6)&(normals[:,2]>.5),0]==0).all())     # beyond reach: synthesis
 def test_unphotographed_side_of_a_thin_board_shows_its_photographed_planks(self):
  # ADR-040: a 2 cm panel photographed on its x=0 face; the x=0.02 face gets the same planks straight across,
  # a thick block's far face (0.5 away) does not.
  from material_synthesis import through_detail
  ys,zs=[a.ravel()/100. for a in np.mgrid[0:60,0:60]]
  front=np.column_stack([np.zeros(ys.size),ys,zs]);back=front+[.02,0,0];far=front+[.5,0,0]
  points=np.vstack([front,back,far]);n=len(front)
  normals=np.vstack([np.tile([-1,0,0.],(n,1)),np.tile([1,0,0.],(n,1)),np.tile([1,0,0.],(n,1))])
  planks=1+.15*np.sign(np.sin(points[:,1]*2*np.pi*5))
  w=np.zeros((len(points),1));w[:n]=1;d=np.ones((len(points),3));d[:n]=planks[:n,None]
  w2,d2=through_detail(points,normals,np.zeros(len(points),int),w,d)
  self.assertTrue((w2[n:2*n,0]==1).all())
  np.testing.assert_allclose(d2[n:2*n,0],planks[n:2*n],atol=1e-6)
  self.assertTrue((w2[2*n:,0]==0).all())
 def test_a_part_missing_from_the_material_answer_becomes_a_material(self):
  # ADR-040 (Vert FIKA): one 'wood' sample taken on a light grey top; oak legs missing. A shadow of the top is not added.
  from material_synthesis import add_missing_families
  rng=np.random.default_rng(1);rgb=np.ones((200,200,3));alpha=np.zeros((200,200))
  rgb[20:80,10:190]=[.80,.81,.82];alpha[20:80,10:190]=1                      # grey top
  rgb[80:95,10:190]=[.55,.56,.57];alpha[80:95,10:190]=1                      # its shaded edge (same colour, darker)
  for x in (20,170):rgb[95:190,x:x+14]=[.78,.60,.40];alpha[95:190,x:x+14]=1   # oak legs
  rgb=np.clip(rgb+rng.normal(0,.01,rgb.shape),0,1)
  top=dict(kind='wood',samplePixels=[],sampleSha256='',meanRgb=[.80,.81,.82],tileScaleMm=300.,status='observed-interior-sample')
  out=add_missing_families([top],rgb,alpha,{},[])
  kinds={s['kind']:s for s in out}
  self.assertEqual(sorted(kinds),['other','wood'])
  self.assertLess(abs(kinds['other']['meanRgb'][0]-.80),.03)                  # the grey top is no longer 'wood'
  self.assertGreater(kinds['wood']['meanRgb'][0]-kinds['wood']['meanRgb'][2],.25)  # the oak colour is the wood
  grey=np.ones((200,200,3))*.8;grey[100:,:]=.5
  self.assertEqual(len(add_missing_families([dict(top)],grey,np.ones((200,200)),{},[])),1)
 def test_product_text_names_the_material(self):
  from material_synthesis import text_material
  job=lambda name,variant:dict(source=dict(name=name,variants=[dict(id='v',name=variant)]),variantId='v')
  self.assertEqual(text_material(job('Coccole DINING TABLE','カラー：テーブル（オーク）')),'wood')
  self.assertEqual(text_material(job('PSF SOFA','ブラウン')),None)
  self.assertEqual(text_material(job('Sofa','PUレザー / ブラウン')),'leather')
 def test_other_angle_photos_are_texture_candidates_only_when_same_product(self):
  from multiview_reconstruction import texture_only_photos
  ok=dict(same_product=True,same_finish=True,same_configuration=True,whole_object=True,confidence=.95,view='front')
  plain=lambda x:dict(cutEdges=0,backgroundDeviation=x)
  photos=[dict(id='a',file='a',assessment=ok,foregroundReview=plain(50)),dict(id='b',file='b',assessment=dict(ok,same_finish=False)),
   dict(id='c',file='c',assessment=dict(ok,view='back'),foregroundReview=plain(0)),dict(id='cut',file='x',assessment=ok,foregroundReview=dict(cutEdges=2,backgroundDeviation=0)),dict(id='d',file='d',assessment=dict(ok,whole_object=False)),
   dict(id='used',file='u',assessment=ok)]
  chosen=texture_only_photos(photos,[dict(id='used')])
  self.assertEqual([p['id'] for p in chosen],['c','a'])
class Contrast(unittest.TestCase):
 def test_unseen_faces_get_the_photographed_fine_grain_but_not_larger_patches(self):
  # ADR-041: raising the 3-24 texel band enlarged the sample tile's own patches (SALA's top became short planks).
  from material_synthesis import match_photo_contrast
  from scipy.ndimage import gaussian_filter
  rng=np.random.default_rng(4);n=400
  fine=rng.normal(0,1,(n,n));coarse=gaussian_filter(rng.normal(0,1,(n,n)),8);coarse/=coarse.std()
  photographed=np.zeros((n,n),bool);photographed[:,:200]=True;unseen=~photographed
  lum=.4*np.exp(np.where(photographed,.06*fine+.06*coarse,.02*fine+.02*coarse))
  colors=np.repeat(lum[:,:,None],3,axis=2).astype(np.float32);area=np.ones((n,n),bool)
  before=np.log(colors[:,:,0]).copy()
  match_photo_contrast(colors,area,photographed,unseen,np.zeros((n,n),np.float32))
  after=np.log(colors[:,:,0])
  band=lambda x,a,b:(gaussian_filter(x,a) if a else x)-gaussian_filter(x,b)
  core=unseen.copy();core[:,:230]=False;core[:30]=False;core[-30:]=False;core[:,-30:]=False
  self.assertGreater(band(after,0,3)[core].std(),2*band(before,0,3)[core].std())              # fine grain raised
  self.assertLess(band(after,3,24)[core].std()/band(before,3,24)[core].std(),1.3)            # patches not enlarged (x2.9 before)
if __name__=='__main__':unittest.main()
