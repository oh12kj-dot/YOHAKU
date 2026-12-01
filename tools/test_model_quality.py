import unittest

import numpy as np

from glass_surface import frame_edges
from local_text_geometry import check_structure, settle, support_mode, validate
from multiview_photos import assessment_order
from multiview_texture import view_dependent_light
from observed_parts import ghost_hardware, remove_slabs, repeated_slots
from shape_generation import stop_candidate


class ShapeChecks(unittest.TestCase):
    def test_near_perfect_front_does_not_hide_depth_or_side_disagreement(self):
        self.assertFalse(stop_candidate(True, False, .17, True, False, []))
        self.assertFalse(stop_candidate(True, False, .05, True, False, [{'state':'disagreement'}]))
        self.assertTrue(stop_candidate(True, False, .17, False, False, [{'state':'unconfirmed'}]))

    def test_rear_and_side_have_priority_but_wrong_finish_is_filtered(self):
        def row(caption, background, colour):
            return dict(caption=caption, reason='', foregroundReview=dict(backgroundDeviation=background,medianLab=colour))
        front=row('正面',0,[50,2,2]);alternate=row('斜め',0,[50,2,2]);rear=row('背面',15,[50,2,2]);side=row('真横',18,[50,2,2]);wrong=row('側面',0,[50,-20,40])
        self.assertEqual(assessment_order([front,alternate,rear,side,wrong],front),[front,rear,side,alternate])


class PartsAndSurface(unittest.TestCase):
    def test_only_repeated_enclosed_slots(self):
        alpha=np.zeros((512,512),np.float32);alpha[70:420,45:460]=1
        for x in range(100,300,40):alpha[150:250,x:x+5]=0
        alpha[280:390,100:105]=0
        alpha[310:420,160:165]=0
        self.assertEqual(len(repeated_slots(alpha)),5)

    def test_passage_through_shallow_board_and_leave_deeper_body(self):
        try:
            import manifold3d as m
        except ImportError:
            self.skipTest('The packaged boolean dependency is required')
        camera=dict(target=[0,0,0], distance=6., normal=[0,1,0],right=[1,0,0],up=[0,0,1],focal=512.,center=[256,256])
        photo=np.zeros((512,512,4),np.float32);photo[75:437,60:453,3]=1
        for x in range(150,350,40):photo[193:319,x:x+5,3]=0
        mesh=m.Manifold.cube((4,.2,4),True).to_mesh64();low=np.array(mesh.vert_properties),np.array(mesh.tri_verts,dtype=np.int64)
        after,_,report=remove_slabs(low,low,camera,photo,1000)
        self.assertEqual(report,{'applied':True,'slots':5})
        np.testing.assert_allclose(np.ptp(after[0],axis=0),np.ptp(low[0],axis=0))
        mesh=m.Manifold.cube((4,2,4),True).to_mesh64();deep=np.array(mesh.vert_properties),np.array(mesh.tri_verts,dtype=np.int64)
        self.assertFalse(remove_slabs(deep,deep,camera,photo,1000)[2]['applied'])

    def test_duplicate_hardware_is_removed_from_panel_only(self):
        photo=np.ones((512,512,4),np.float32);photo[:,:,:3]=[.58,.38,.21]
        photo[247:250,210:265,:3]=.75
        depth=np.full((512,512),.25);depth[257:261,210:265]=.27
        ghost=ghost_hardware(photo,depth)
        self.assertTrue(ghost[248,240]);self.assertFalse(ghost[258,240])
        self.assertFalse(ghost_hardware(photo,np.full_like(depth,.25)).any())

    def test_persistent_grain_and_different_material_stay(self):
        a=np.full((3,3),1.3);b=np.array([[1,1,1],[1.26,1.26,1.26],[1,1,1]])
        source=np.tile([.5,.3,.2],(3,1));other=source.copy();other[2]=[.2,.3,.5]
        np.testing.assert_array_equal(view_dependent_light(a,b,source,other),[True,False,False])

    def test_registered_glass_frame_edge_is_protected(self):
        camera=dict(target=[0,0,0],distance=4.,normal=[0,1,0],right=[1,0,0],up=[0,0,1],focal=128.,center=[64,64])
        vertices=np.array([[-1,0,-1],[1,0,-1],[1,0,1],[-1,0,1]],float)
        faces=np.array([[0,1,2],[0,2,3]],dtype=np.int64)
        centres=np.array([[-.05,0,0],[.05,0,0]])
        source=np.ones((128,128,4),float);source[:,:64,:3]=.25
        self.assertTrue(frame_edges(vertices,faces,centres,[0],[1],camera,source)[0])
        source[:,:,:3]=.75
        self.assertFalse(frame_edges(vertices,faces,centres,[0],[1],camera,source)[0])


class TextSupport(unittest.TestCase):
    def test_small_mounting_gap_is_closed_but_large_gap_is_rejected(self):
        bracket=dict(role='取付板',center=[.5,.95,.5],size=[.2,.05,.2],rotation=[0]*3)
        housing=dict(role='本体',center=[.5,.8,.5],size=[.8,.2,.3],rotation=[0]*3)
        size=[800,250,300]
        with self.assertRaises(ValueError):check_structure([bracket,housing],size,'wall')
        check_structure(settle([bracket,housing],size,'wall'),size,'wall')
        housing['center'][1]=.45
        with self.assertRaises(ValueError):check_structure(settle([bracket,housing],size,'wall'),size,'wall')

    def test_attached_wall_parts_need_no_floor_but_detached_parts_fail(self):
        mode=support_mode('壁掛けエアコン');self.assertEqual(mode,'wall')
        def part(role,center,size):return dict(role=role,center=center,size=size,shape='box',rotation=[0]*3,material='white')
        body=part('本体',[.5,.7,.6],[.6,.6,.35]);lid=part('フラップ',[.5,.365,.6],[.6,.07,.2])
        size=[800,260,300]
        recipe=dict(supported=True,name='エアコン',note='概形',sizeMm=size,parts=[body,lid])
        self.assertIs(validate(recipe,mode),recipe)
        check_structure(recipe['parts'],size,mode)
        with self.assertRaises(ValueError):validate(recipe)
        lid['center']=[.5,.1,.1]
        with self.assertRaises(ValueError):check_structure(recipe['parts'],size,mode)
        self.assertEqual(support_mode('天井吊り照明'),'ceiling')
        self.assertEqual(support_mode('床置きエアコン'),'floor')
