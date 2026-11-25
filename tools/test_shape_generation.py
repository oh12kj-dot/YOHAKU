from pathlib import Path
import sys,unittest
root=Path(__file__).resolve().parents[1]
sys.path[:0]=[str(root/'apps/ue/Tools'),str(root/'local-runtime/triposr_packages'),str(root/'local-runtime/python_packages')]
import numpy as np,trimesh
import shape_generation as SG,surface_normals as SN
from mesh_photo_camera import _squared_distance,_compare

class Shape(unittest.TestCase):
    def test_every_hole_is_closed_with_matching_winding(self):
        for drop in ([0],[0,1,2,3],list(range(0,60,3)),[5,6,7,200,201,300]):
            m=trimesh.creation.icosphere(subdivisions=3);f=np.delete(np.asarray(m.faces),drop,axis=0)
            self.assertGreater(SG.open_edges(f)[0],0)
            closed=SG.close_holes(np.asarray(m.vertices),f);self.assertEqual(SG.open_edges(closed)[0],0)
            mesh=trimesh.Trimesh(m.vertices,closed,process=False);self.assertTrue(mesh.is_winding_consistent);self.assertGreater(mesh.volume,3.5)
    def test_crumb_measures_separate_small_far_pieces(self):
        a=trimesh.creation.box((1,1,1));b=trimesh.creation.box((.02,.02,.02));b.apply_translation((3,0,0));m=trimesh.util.concatenate([a,b])
        face,area,span=SG.pieces(np.asarray(m.vertices),np.asarray(m.faces));self.assertEqual(len(area),2)
        self.assertLess(area.min()/area.max(),SG.CRUMB_AREA);self.assertLess(span.min()/span.max(),SG.CRUMB_SPAN)
    def test_only_an_invented_floor_is_removed(self):
        d=np.zeros((64,64,64),bool);d[18:46,24:40,30:36]=True;self.assertIsNone(SG.without_floor(d))
        d[:,:,28:30]=True;out=SG.without_floor(d);self.assertEqual(out.shape,(32,32,32));w=np.argwhere(out);self.assertEqual(np.ptp(w,axis=0)[0]+1,32)
        self.assertLess(abs((np.ptp(w,axis=0)[1]+1)/32-16/28),.08)
        table=np.zeros((64,64,64),bool);table[:,:,50:53]=True;table[30:34,30:34,10:50]=True;self.assertIsNone(SG.without_floor(table))      # a full top, not a floor
        plinth=np.zeros((64,64,64),bool);plinth[:,:,10:12]=True;plinth[2:62,2:62,12:40]=True;self.assertIsNone(SG.without_floor(plinth))     # a cabinet on its base
    def test_structure_takes_the_listed_proportions_and_keeps_thin_parts(self):
        d=np.zeros((64,64,64),bool);d[2:62,20:40,24:30]=True;d[2:62,20:40,18:20]=True            # a top and a shelf with a gap
        for x in (4,58):
            for y in (20,38):d[x:x+2,y:y+2,4:24]=True                  # legs one 32-cell wide
        gap=SG.proportion_gap([60,20,26],[1200,800,520]);self.assertLess(gap[1],-.4)
        out=SG.with_proportions(d,gap);w=np.argwhere(out);ext=np.ptp(w,axis=0)+1
        self.assertLess(np.abs(SG.proportion_gap(ext,[1200,800,520])).max(),.06);self.assertEqual((ext[0],ext[2]),(30,13))
        np.testing.assert_array_equal(out.any((0,1))[w[:,2].min():][:13],d.any((0,1))[4:30:2])
        feet=np.argwhere(out[:,:,w[:,2].min()]);self.assertEqual(len(feet),4);self.assertEqual(np.ptp(feet[:,1])+1,ext[1])       # same thin legs, at the new corners
        shrunk=SG.with_proportions(d,np.array([0,.5,0]));self.assertEqual(np.ptp(np.argwhere(shrunk),axis=0)[1]+1,6)
        self.assertIsNone(SG.with_proportions(d,np.array([-.3,0,0])))                                 # no room to grow
        odd=np.zeros((64,64,64),bool);odd[3:62,21:40,5:30]=True;self.assertEqual(SG.with_proportions(odd,np.array([0,.2,-.2])).shape,(32,32,32))
    def test_voxel_surface_is_the_closed_outer_skin(self):
        d=np.zeros((16,16,16),bool);d[2:12,4:8,0:6]=True;v,f=SG.voxel_surface(d);self.assertEqual(SG.open_edges(f),(0,0))
        self.assertAlmostEqual(trimesh.Trimesh(v,f,process=False).area,2*(10*4+10*6+4*6));np.testing.assert_allclose(np.ptp(v,axis=0),(10,4,6))
    def test_structure_stays_as_generated_when_it_agrees(self):
        d=np.zeros((64,64,64),bool);d[2:62,10:40,0:20]=True
        out,report=SG.listed_structure(d,None,[1200,600,400]);self.assertIsNone(out);self.assertLess(max(np.abs(report['before'])),SG.PROPORTION_STEP)
    def test_turn_puts_the_photographed_side_in_front(self):
        for azimuth,expected in ((0,0),(20,0),(-34,0),(65,0),(134,2),(-164,2),(176,2),(88,1),(-92,3)):
            self.assertEqual(SG.turns(azimuth,np.array([1.,.8,.7]),None),expected,azimuth)
        # A camera straight at +X must see the rotated shape's front (+Y).
        np.testing.assert_allclose(SG.rotate(np.array([[1.,0,0]]),1),[[0,1,0]])
        np.testing.assert_allclose(SG.rotate(np.array([[0.,-1,0]]),2),[[0,1,0]])
        np.testing.assert_allclose(SG.rotate(np.array([[-1.,0,0]]),3),[[0,1,0]])
    def test_listed_proportions_turn_a_sideways_shape(self):
        self.assertIn(SG.turns(30,np.array([2.,1.,.5]),np.array([980,2030,420.])),(1,3))
        self.assertEqual(SG.turns(30,np.array([2.,1.,.5]),np.array([2030,980,420.])),0)
        self.assertEqual(SG.turns(30,np.array([1.,.95,.5]),np.array([830,820,750.])),0)
    def test_editor_frame_keeps_the_picture_and_a_positive_volume(self):
        m=trimesh.creation.box((1,2,3));v,f=SG.to_editor(m.vertices,m.faces)
        self.assertGreater(trimesh.Trimesh(v,f,process=False).volume,0);np.testing.assert_allclose(np.ptp(v,axis=0),(1,3,2))

class Normals(unittest.TestCase):
    def quad(self,mirrored=False):
        v=np.array([[0,0,0],[1,0,0],[1,1,0],[0,1,0]],float);f=np.array([[0,1,2],[0,2,3]])
        uv=np.array([[0,1],[1,1],[1,0],[0,0]],float)
        if mirrored:uv[:,0]=1-uv[:,0]
        return v,f,uv
    def test_frame_follows_the_uv_directions_like_native(self):
        for mirrored in (False,True):
            v,f,uv=self.quad(mirrored);solid=np.vstack([v,v+[0,0,-1]]);faces=np.vstack([f,f[:,::-1]+4])      # a thin closed-ish pair: top faces up
            n,t,b=SN.frames(solid,faces,np.vstack([uv,uv]))
            np.testing.assert_allclose(n[:4],np.tile([0,0,1.],(4,1)),atol=1e-9)
            np.testing.assert_allclose(t[:4],np.tile([-1. if mirrored else 1.,0,0],(4,1)),atol=1e-9)
            np.testing.assert_allclose(b[:4],np.tile([0,-1.,0],(4,1)),atol=1e-9)      # V grows downward (toward -Y)
    def test_combining_with_a_flat_map_changes_nothing(self):
        rng=np.random.default_rng(1);n=rng.normal(size=(16,16,3));n[...,2]=np.abs(n[...,2])+1;n/=np.linalg.norm(n,axis=-1,keepdims=True);flat=np.zeros_like(n);flat[...,2]=1
        np.testing.assert_allclose(SN.combine(n*.5+.5,flat*.5+.5),n*.5+.5,atol=1e-6);np.testing.assert_allclose(SN.combine(flat*.5+.5,n*.5+.5),n*.5+.5,atol=1e-6)

class Choice(unittest.TestCase):
    def table(self,rear):
        parts=[trimesh.creation.box((1,.6,.05),trimesh.transformations.translation_matrix((0,0,.7)))]
        for x in (-.45,.45):
            for y in (-.25,.25):
                low=0 if y>0 else rear;parts.append(trimesh.creation.box((.05,.05,.7-low),trimesh.transformations.translation_matrix((x,y,(.7+low)/2))))
        m=trimesh.util.concatenate(parts);return m.vertices,m.faces
    def test_a_table_with_rear_legs_in_the_air_does_not_stand(self):
        self.assertTrue(SG.stands(*self.table(0.))[0]);ok,margin=SG.stands(*self.table(.5));self.assertFalse(ok);self.assertLess(margin,0)
    def test_a_pedestal_stands(self):
        m=trimesh.util.concatenate([trimesh.creation.box((.4,.4,.05)),trimesh.creation.box((.05,.05,.7),trimesh.transformations.translation_matrix((0,0,.35))),trimesh.creation.box((.8,.8,.05),trimesh.transformations.translation_matrix((0,0,.7)))])
        self.assertTrue(SG.stands(m.vertices,m.faces)[0])
    def merge(self,samples,second,kinds,seen=True):
        import surface_colour as SC
        found=[dict(share=.7,rgb=[.36,.2,.1]),dict(share=.3,rgb=second)]
        return SC.merge_shades(np.array([[0,1]]),found,[np.array([.36,.2,.1]),np.array(second) if seen else None],kinds,samples)[1]
    def test_one_photographed_wood_joins_its_lit_shade(self):
        one=[dict(kind='wood')];kinds=[('wood',0),('wood',0)]
        self.assertEqual(self.merge(one,[.72,.49,.3],kinds),[0]);self.assertEqual(self.merge(one*2,[.72,.49,.3],kinds),[0,1])
    def test_an_unseen_plain_underside_joins_the_wood_but_a_seen_plastic_stays(self):
        one=[dict(kind='wood')];kinds=[('wood',0),('plastic',None)]
        self.assertEqual(self.merge(one,[.5,.5,.5],kinds,False),[0]);self.assertEqual(self.merge(one,[.5,.5,.5],kinds),[0,1])
class Camera(unittest.TestCase):
    def test_fast_distance_is_exact(self):
        from scipy.ndimage import distance_transform_edt,binary_erosion
        rng=np.random.default_rng(3);source=rng.random((48,64))>.97
        np.testing.assert_allclose(np.sqrt(_squared_distance(source)),distance_transform_edt(~source),atol=1e-9)
        a=np.zeros((64,64),bool);b=a.copy();a[10:40,12:50]=True;b[14:44,10:48]=True
        edge=b&~binary_erosion(b);iou,distance=_compare(a,b,distance_transform_edt(~edge),edge,12.)
        ea=a&~binary_erosion(a);expected=(np.minimum(distance_transform_edt(~edge)[ea],12).mean()+np.minimum(distance_transform_edt(~ea)[edge],12).mean())/2
        self.assertAlmostEqual(iou,(a&b).sum()/(a|b).sum());self.assertAlmostEqual(distance,expected)
    def test_pattern_decides_only_with_a_clear_margin(self):
        from multiview_texture import choose_by_pattern
        self.assertEqual(choose_by_pattern([.4,.05]),0);self.assertEqual(choose_by_pattern([.02,None]),1);self.assertEqual(choose_by_pattern([.5,None]),0)
        self.assertIsNone(choose_by_pattern([.3,.27]));self.assertIsNone(choose_by_pattern([.1,.0]));self.assertIsNone(choose_by_pattern([None,None]))
if __name__=='__main__':unittest.main()
