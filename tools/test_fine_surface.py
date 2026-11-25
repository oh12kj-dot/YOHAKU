from pathlib import Path
import sys,unittest
root=Path(__file__).resolve().parents[1]
sys.path[:0]=[str(root/'apps/ue/Tools'),str(root/'local-runtime/triposr_packages'),str(root/'local-runtime/python_packages')]
import numpy as np,trimesh
import shape_generation as SG

def grid(height,n=200,size=1.):
    """Slab with a relief height(x,z) on its front (+Y)."""
    x,z=np.meshgrid(np.linspace(0,size,n),np.linspace(0,size,n),indexing='ij');front=np.stack([x,np.full_like(x,.1)+height(x,z),z],-1).reshape(-1,3);back=np.stack([x,np.zeros_like(x),z],-1).reshape(-1,3)
    i=np.arange(n*n).reshape(n,n);a,b,c,d=i[:-1,:-1].ravel(),i[1:,:-1].ravel(),i[1:,1:].ravel(),i[:-1,1:].ravel();top=np.concatenate([np.stack([a,c,b],1),np.stack([a,d,c],1)])
    return np.vstack([front,back]),np.vstack([top,top[:,::-1]+n*n])

class FineSurface(unittest.TestCase):
    def test_fewer_faces_keeps_edges_straight(self):
        m=trimesh.creation.box((1,.4,.8))
        for _ in range(6):m=m.subdivide()
        v,f=SG.fewer_faces(m.vertices,m.faces,4000);self.assertLessEqual(len(f),4020);self.assertGreater(len(f),8)
        # Every vertex is still on the box and every face on one of its sides.
        off=np.max(np.abs(v)/[.5,.2,.4],axis=1);self.assertLess(np.abs(off-1).max(),1e-4)
        a,b,c=v[f[:,0]],v[f[:,1]],v[f[:,2]];n=np.cross(b-a,c-a);n/=np.linalg.norm(n,axis=1,keepdims=True);self.assertGreater(np.abs(n).max(1).min(),.9999)
    def test_fewer_faces_drops_flat_faces_only(self):
        m=trimesh.creation.icosphere(subdivisions=6);v,f=SG.fewer_faces(m.vertices,m.faces,8000);self.assertLess(np.abs(np.linalg.norm(v,axis=1)-1).max(),.004);self.assertEqual(SG.open_edges(f)[0],0)
    def pieces(self,see_through=False):
        outer=trimesh.creation.icosphere(subdivisions=4,radius=1);hollow=trimesh.creation.icosphere(subdivisions=4,radius=.8);leg=trimesh.creation.cylinder(.2,1);leg.apply_translation((2,0,0));crumb=trimesh.creation.icosphere(subdivisions=1,radius=.01);crumb.apply_translation((0,3,0))
        v=[];f=[];n=0
        for m,flip in ((outer,0),(hollow,1),(leg,0),(crumb,0)):v.append(m.vertices);f.append((m.faces[:,::-1] if flip else m.faces)+n);n+=len(m.vertices)
        v,f=np.vstack(v),np.vstack(f);face,keep=SG.own_pieces(v,f,see_through);kept=keep[face];sizes=np.cumsum([0,len(outer.faces),len(hollow.faces),len(leg.faces),len(crumb.faces)]);return [bool(kept[a:b].all()) for a,b in zip(sizes[:-1],sizes[1:])]
    def test_parts_stay_and_cavities_go(self):
        self.assertEqual(self.pieces(),[True,False,True,False]);self.assertEqual(self.pieces(True),[True,True,True,False])
    def test_broken_relief_is_found_and_whole_grooves_are_not(self):
        flat,faces=grid(lambda x,z:0*x)
        def dashes(x,z):return np.where((np.abs((x*40)%1-.5)<.22)&(np.abs((z*25)%1-.5)<.3),-.006,0.)
        def grooves(x,z):return np.where(np.abs((x*6)%1-.5)<.03,-.006,0.)
        broken,_=grid(dashes);whole,_=grid(grooves)
        self.assertGreaterEqual(SG.pitted(broken,faces,flat,faces,1.),SG.PITTED);self.assertLess(SG.pitted(whole,faces,flat,faces,1.),SG.PITTED);self.assertEqual(SG.pitted(flat,faces,flat,faces,1.),0)
if __name__=='__main__':unittest.main()
