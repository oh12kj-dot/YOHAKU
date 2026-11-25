from pathlib import Path
import sys,unittest
root=Path(__file__).resolve().parents[1]
sys.path[:0]=[str(root/'apps/ue/Tools'),str(root/'local-runtime/triposr_packages'),str(root/'local-runtime/python_packages')]
import numpy as np,trimesh
import photo_registration as PR,glass_surface as GS
from photo_camera import basis,project

def cabinet():
    """A box with two raised drawer fronts: outline and inner lines."""
    parts=[trimesh.creation.box((1000,400,800))]
    for z,hgt in ((-180,380),(210,300)):
        front=trimesh.creation.box((900,30,hgt));front.apply_translation((0,205,z));parts.append(front)
    m=trimesh.util.concatenate(parts).subdivide().subdivide();m.apply_translation((0,0,400));return np.asarray(m.vertices),np.asarray(m.faces)
def camera(azimuth,elevation,distance=3200,focal=2300,center=(512,512)):
    n,r,u=basis(azimuth,elevation,0);return dict(target=[0,0,400.],normal=list(n),right=list(r),up=list(u),distance=distance,focal=focal,center=list(center))

class Registration(unittest.TestCase):
    def setUp(self):
        self.v,self.f=cabinet();self.draw=lambda c,shape=(1024,1024):PR.rendered(self.v,self.f,c,shape,lambda p:np.full((len(p),3),.6))
    def photo(self,c):
        layers,points=self.draw(c);shown=np.isfinite(points[:,:,0]);n=np.stack(layers[3:],-1)/PR.SHADE;light=.5+.4*np.clip(n@np.array([.3,.8,.5]),0,1);return np.concatenate([np.repeat((light*shown)[:,:,None],3,2),shown[:,:,None]],2).astype(np.float32)
    def test_camera_comes_back_to_the_photographed_lines(self):
        true=camera(28,12);start=camera(31,10.5,3500,2480,(518,508));photo=self.photo(true);found,report=PR.refine(photo,start,self.draw)
        self.assertTrue(report['applied'],report);error=lambda c:np.abs(project(self.v,c)[0]-project(self.v,true)[0]).mean()
        self.assertLess(error(found),1.6);self.assertLess(error(found),error(start)*.25);self.assertGreater(report['outlineAfter'],report['outlineBefore'])
    def test_exact_camera_stays(self):
        true=camera(-20,8);found,report=PR.refine(self.photo(true),true,self.draw);self.assertLess(np.abs(project(self.v,found)[0]-project(self.v,true)[0]).mean(),.8)
    def test_photo_without_lines_changes_nothing(self):
        start=camera(28,12);photo=np.zeros((1024,1024,4),np.float32);photo[300:700,300:700]=[.5,.5,.5,1];found,report=PR.refine(photo,start,self.draw)
        if not report['applied']:self.assertIs(found,start)
        else:self.assertGreater(report['outlineAfter'],report['outlineBefore']-.005)
    def test_halved_view_keeps_the_picture(self):
        c=camera(15,5);xy=project(self.v,c)[0];np.testing.assert_allclose(project(self.v,PR.halved(c))[0],(xy+.5)*.5-.5,atol=1e-6)
        np.testing.assert_allclose(PR.halved(PR.halved(c),2.)['center'],c['center'],atol=1e-9)

class Glass(unittest.TestCase):
    def case(self,inside=True,spot=False):
        """A cabinet whose front is one pane; hollow (with a real inner side) or solid behind the pane."""
        outer=trimesh.creation.box((600,400,800)).subdivide().subdivide().subdivide().subdivide();v,f=np.asarray(outer.vertices),np.asarray(outer.faces);parts=[(v,f)]
        if inside:
            box=trimesh.creation.box((560,360,760)).subdivide().subdivide().subdivide().subdivide();parts.append((np.asarray(box.vertices),np.asarray(box.faces)[:,::-1]))
        v=np.vstack([p[0] for p in parts]);shift=0;faces=[]
        for a,b in parts:faces.append(b+shift);shift+=len(a)
        f=np.vstack(faces);v=v+[0,0,400];c=v[f].mean(1);pane=(c[:,1]>150)&(np.abs(c[:,0])<240)&(np.abs(c[:,2]-400)<320)
        if spot:pane=(c[:,1]>150)&(np.abs(c[:,0])<30)&(np.abs(c[:,2]-400)<30)
        a=np.ones(len(c));a[pane]=.4;return v,f,dict(points=np.repeat(c,8,0)+np.random.default_rng(0).normal(0,.5,(len(c)*8,3)),values=np.column_stack([np.full((len(c)*8,5),.5),np.repeat(a,8)])),pane
    def test_pane_in_front_of_a_real_inside_is_glass_on_both_sides(self):
        v,f,field,pane=self.case();faces,report=GS.glass_faces(v,f,field);found=np.zeros(len(f),bool);found[faces]=True
        self.assertGreater((found&pane).sum()/pane.sum(),.85);self.assertLess((found&~pane).sum()/len(f),.03);self.assertEqual(faces,sorted(set(faces)))
        self.assertEqual(GS.glass_faces(v,f[:,::-1],field)[0],faces)          # winding of the app's triangle list
    def test_solid_block_behind_the_pane_stays_opaque(self):
        v,f,field,_=self.case(inside=False);self.assertEqual(GS.glass_faces(v,f,field)[0],[])
    def test_spots_and_opaque_products_have_no_glass(self):
        v,f,field,_=self.case(spot=True);self.assertEqual(GS.glass_faces(v,f,field)[0],[])
        field['values'][:,5]=1;self.assertEqual(GS.glass_faces(v,f,field)[0],[]);self.assertEqual(GS.glass_faces(v,f,dict(field,values=field['values'][:,:5]))[0],[])

class Order(unittest.TestCase):
    def test_clean_photos_of_the_same_finish_are_asked_first(self):
        import multiview_photos as MP
        def row(name,lab,background,share=.3,reason=''):return dict(id=name,reason=reason,foregroundReview=dict(medianLab=lab,backgroundDeviation=background,foregroundShare=share,bounds=[0,0,9,9],cutEdges=0,aspect=1.,mirrorIoU=.9))
        primary=row('main',[40,15,20],30);photos=[row('room',[44,10,10],60,.8),row('side',[41,15,21],22),row('back',[38,14,18],25),primary,row('studio',[40,16,20],4),row('green',[40,-40,30],4)]
        original=MP.finish_color_match;MP.finish_color_match=lambda a,b:np.linalg.norm(np.array(a['medianLab'])-b['medianLab'])<30
        try:names=[p['id'] for p in MP.assessment_order(photos,primary)]
        finally:MP.finish_color_match=original
        self.assertEqual(names[0],'main');self.assertEqual(names[1],'studio');self.assertLess(names.index('side'),names.index('room'));self.assertLess(names.index('back'),names.index('room'));self.assertNotIn('green',names)
        self.assertEqual(photos[-1]['reason'],'different-finish-colour')

if __name__=='__main__':unittest.main()
