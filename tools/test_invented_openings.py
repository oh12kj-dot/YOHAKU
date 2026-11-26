from pathlib import Path
import sys,unittest
root=Path(__file__).resolve().parents[1]
sys.path[:0]=[str(root/'apps/ue/Tools'),str(root/'local-runtime/triposr_packages'),str(root/'local-runtime/python_packages')]
import numpy as np
from skimage.measure import marching_cubes
import photo_registration as PR,invented_openings as IO
from photo_camera import basis

PITCH=5.   # mm per voxel
def cabinet(cut=None):
    """A 600 x 400 x 800 mm block (front toward +Y, standing on z=0); `cut` (x0, x1, z0, z1, depth) is carved into its front."""
    solid=np.zeros((124,84,164),bool);solid[2:122,2:82,2:162]=True
    if cut:
        x0,x1,z0,z1,depth=cut;ix=lambda x:int(round(x/PITCH))+62;iz=lambda z:int(round(z/PITCH))+2
        solid[ix(x0):ix(x1),82-int(round(depth/PITCH)):82,iz(z0):iz(z1)]=False
    v,f,_,_=marching_cubes(np.pad(solid,1).astype(np.float32),.5);v=(v-1-[62,42,2])*PITCH;return v,f[:,::-1].copy()
def camera(azimuth=8,elevation=12,distance=3000,focal=2200):
    n,r,u=basis(azimuth,elevation,0);return dict(target=[0,0,400.],normal=list(n),right=list(r),up=list(u),distance=distance,focal=focal,center=[512,512])
def photo(v,f,c):
    layers,points=PR.rendered(v,f,c,(1024,1024),lambda p:np.full((len(p),3),.6));shown=np.isfinite(points[:,:,0]);n=np.stack(layers[3:],-1)/PR.SHADE
    light=.45+.45*np.clip(n@np.array([.3,.8,.5]),0,1);return np.concatenate([np.repeat((light*shown)[:,:,None],3,2),shown[:,:,None]],2).astype(np.float32)
def seen(v,f,c):return PR.rendered(v,f,c,(1024,1024),lambda p:np.full((len(p),3),.6))[1]

SLOT=(-125,125,500,530,150)   # 250 mm wide, 30 mm tall, 150 mm deep
class Openings(unittest.TestCase):
    def setUp(self):self.c=camera()
    def test_slot_the_photo_does_not_show_is_covered_at_the_front(self):
        v,f=cabinet(SLOT);cover,level,report=IO.invented(seen(v,f,self.c),self.c,photo(*cabinet(),self.c))
        self.assertEqual(report['covered'],1,report);self.assertGreater(cover.sum(),300)
        sv,sf=IO.cover_sheet(cover,level,IO.depth_view(seen(v,f,self.c),self.c),self.c)
        inner=sv[(np.abs(sv[:,0])<100)&(sv[:,2]>505)&(sv[:,2]<525)]
        self.assertGreater(len(inner),50);np.testing.assert_allclose(inner[:,1],197.5,atol=PITCH)   # on the front face (within the voxel bevel), not 150 mm inside
    def test_only_what_lies_inside_the_pit_loses_its_colour(self):
        v,f=cabinet(SLOT);pts=seen(v,f,self.c);cover,level,_=IO.invented(pts,self.c,photo(*cabinet(),self.c));z=IO.depth_view(pts,self.c)
        from photo_camera import project
        probe=np.array([[0,150,515.],[0,198,515.],[0,-200,515.],[0,100,700.]])   # inside the slot, its cover, the back, elsewhere
        xy,depth=project(probe,self.c);self.assertEqual(IO.inside_pits(xy,depth,cover,level,z).tolist(),[True,False,False,False])
    def test_a_shaded_recess_is_real(self):
        v,f=cabinet(SLOT);z=IO.depth_view(seen(v,f,self.c),self.c);labels,count,_=IO.pits(z,float(np.nanmedian(z))/self.c['focal']);region=labels==1
        p=photo(*cabinet(),self.c);self.assertLess(IO.shade(region,labels>0,p),IO.DARK)       # the front runs on through it
        p[region,:3]*=.5;self.assertGreater(IO.shade(region,labels>0,p),IO.DARK)             # in shadow: a real recess
        _,_,report=IO.invented(seen(v,f,self.c),self.c,p);self.assertEqual(report['covered'],0,report)
    def test_slot_the_photo_shows_stays(self):
        v,f=cabinet(SLOT);_,_,report=IO.invented(seen(v,f,self.c),self.c,photo(v,f,self.c))
        self.assertEqual(len(report['pits']),1,report);self.assertEqual(report['covered'],0,report)
    def test_gap_the_background_shows_through_stays(self):
        v,f=cabinet(SLOT);p=photo(*cabinet(),self.c);hole=photo(v,f,self.c);pts=seen(v,f,self.c)
        z=IO.depth_view(pts,self.c);gap=np.isfinite(z)&(z>np.nanmin(z)+60)&(np.abs(np.arange(1024)-512)[None,:]<100);p[gap]=[1,1,1,0]
        _,_,report=IO.invented(pts,self.c,p);self.assertEqual(report['covered'],0,report)
    def test_wide_open_shelf_is_no_pit(self):
        v,f=cabinet((-250,250,350,650,300));_,_,report=IO.invented(seen(v,f,self.c),self.c,photo(*cabinet(),self.c))
        self.assertEqual([p for p in report['pits'] if p['pixels']>2000],[],report);self.assertEqual(report['covered'],0,report)
    def test_shallow_groove_is_no_pit(self):
        v,f=cabinet((-125,125,500,520,5));_,_,report=IO.invented(seen(v,f,self.c),self.c,photo(*cabinet(),self.c))
        self.assertEqual(report['pits'],[],report)
    def test_solid_block_has_nothing_to_cover(self):
        v,f=cabinet();cover,_,report=IO.invented(seen(v,f,self.c),self.c,photo(v,f,self.c));self.assertFalse(cover.any());self.assertEqual(report['pits'],[])

class Pose(unittest.TestCase):
    def test_poses_of_another_elevation_in_the_same_basin_are_alternatives(self):
        from mesh_photo_camera import near_alternatives
        row=lambda iou,az,el:(dict(iou=iou,meanBoundary=.2),[az,el])
        turn=lambda r:abs(r[1][0])
        found=near_alternatives([row(.988,-.17,11),row(.994,.2,22),row(.99,.1,13),row(.99,170,20)],turn)
        self.assertEqual([r[1][1] for r in found],[22])   # 13 degrees is the same pose; the far side is no alternative
    def test_registration_is_decided_by_lines_then_outline(self):
        from photo_registration import better_registration as better
        report=lambda lines,outline:dict(after=lines,outlineAfter=outline)
        self.assertTrue(better(report(3.12,.9762),report(6.55,.9772)))    # USM: much closer lines
        self.assertTrue(better(report(4.47,.9896),report(4.44,.9854)))    # NORA: as close lines, clearly better outline
        self.assertFalse(better(report(4.44,.9854),report(4.47,.9896)))
        self.assertFalse(better(report(4.0,.95),report(4.2,.99)))         # closer lines that lose the outline

if __name__=='__main__':unittest.main()
