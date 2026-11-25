from pathlib import Path
import sys,unittest
root=Path(__file__).resolve().parents[1]
sys.path[:0]=[str(root/'apps/ue/Tools'),str(root/'local-runtime/triposr_packages'),str(root/'local-runtime/python_packages')]
import numpy as np,trimesh
import shape_generation as SG,surface_colour as SC

def cabinet(drawers=True,frame=False):
    """1000 x 400 x 800 box, front toward +Y, with the front's two drawers and a knob repeated on the back."""
    parts=[trimesh.creation.box((1000,400,800))]
    if frame:
        # Open shelf: four boards, no panel behind.
        parts=[trimesh.creation.box(s) for s in ((1000,400,30),(1000,400,30),(30,400,800),(30,400,800))]
        for m,t in zip(parts,((0,0,385),(0,0,-385),(485,0,0),(-485,0,0))):m.apply_translation(t)
    if drawers:
        for side in (1,-1):
            for z in (-180,200):
                front=trimesh.creation.box((900,12,330));front.apply_translation((0,side*206,z));parts.append(front)
                knob=trimesh.creation.box((40,40,40));knob.apply_translation((0,side*228,z));parts.append(knob)
    m=trimesh.util.concatenate(parts)
    for _ in range(4):m=m.subdivide()
    v=np.asarray(m.vertices)+[0,0,400];f=np.asarray(m.faces);rng=np.random.default_rng(0);p,i=trimesh.sample.sample_surface(trimesh.Trimesh(v,f,process=False),200000,seed=1);c=np.full((len(p),6),.5)
    c[(np.abs(p[:,0])>430)&(p[:,1]<-195),:3]=.2
    return v,f,dict(points=np.asarray(p,np.float32),values=c.astype(np.float32))

class PlainBack(unittest.TestCase):
    def test_repeated_front_becomes_one_panel(self):
        v,f,field=cabinet();before=SG.back_relief(v,f);self.assertTrue(before['copied'])
        lv,lf,hv,hf,fd,report=SG.plain_back(v,f,v,f,field);self.assertTrue(report['applied'],report);after=SG.back_relief(lv,lf);self.assertLess(after['share'],before['share']*.6);rim=(np.abs(lv[:,0])<400)&(np.abs(lv[:,2]-400)<300)&(lv[:,1]<-150);self.assertGreater(lv[rim,1].min(),-216);self.assertFalse(after['copied'])
        self.assertEqual(lf.max(),len(lv)-1);self.assertEqual(hf.max(),len(hv)-1)
        # The front stays as it was, and so does everything that is not the rear.
        kept=v[:,1]>-150;np.testing.assert_array_equal(lv[:len(v)][kept],v[kept]);np.testing.assert_array_equal(fd['points'][field['points'][:,1]>-150],field['points'][field['points'][:,1]>-150])
        # The new sheet faces backwards.
        new=lf[len(f):];n=np.cross(lv[new[:,1]]-lv[new[:,0]],lv[new[:,2]]-lv[new[:,0]]);self.assertTrue((n[:,1]<0).all())
    def test_open_shelf_is_left_alone(self):
        v,f,field=cabinet(drawers=False,frame=True);out=SG.plain_back(v,f,v,f,field);self.assertFalse(out[-1]['applied']);self.assertIs(out[0],v);self.assertIs(out[4],field)

class Residual(unittest.TestCase):
    def test_overshoot_is_taken_back(self):
        d=np.zeros((64,64,64),bool);d[20:44,20:40,4:60]=True
        first=SG.with_proportions(d,np.array([0.,.29,0.]));second=SG.with_proportions(d,np.array([0.,.29-.16,0.]),SG.PROPORTION_STEP/3)
        depth=lambda a:int(np.ptp(np.argwhere(a)[:,1])+1);self.assertEqual((depth(first),depth(second)),(7,9))

class Grain(unittest.TestCase):
    def field(self,pattern):
        x,y,z=np.meshgrid(np.arange(200),np.arange(100),np.arange(2),indexing='ij');p=np.stack([x,y,z],-1).reshape(-1,3).astype(np.float32);t=pattern(p);return dict(points=p/512,values=np.column_stack([np.repeat(t[:,None],3,1),np.zeros((len(p),3))]).astype(np.float32)),t
    def test_weave_becomes_boards(self):
        f,t=self.field(lambda p:.5+.03*np.sin(p[:,1]*1.3)+.02*np.sin(p[:,0]*1.3));out=SC.along_grain(f)['values'][:,0];p=f['points']*512;inner=(p[:,0]>20)&(p[:,0]<180)&(p[:,1]>10)&(p[:,1]<90)
        along=lambda a:np.ptp(a[inner&(np.rint(p[:,1])==50)&(np.rint(p[:,2])==0)]);across=lambda a:np.ptp(a[inner&(np.rint(p[:,0])==100)&(np.rint(p[:,2])==0)])
        self.assertLess(along(out),along(t)*.35);self.assertGreater(across(out),.8*.06)
    def test_joint_stays(self):
        f,t=self.field(lambda p:np.where(p[:,0]<100,.5,.3));out=SC.along_grain(f)['values'][:,0];self.assertLess(np.abs(out-t).max(),.01)
if __name__=='__main__':unittest.main()
