from pathlib import Path
import sys,unittest
root=Path(__file__).resolve().parents[1]
sys.path[:0]=[str(root/'apps/ue/Tools'),str(root/'local-runtime/triposr_packages'),str(root/'local-runtime/python_packages')]
import numpy as np
import surface_colour as SC

def cushion_and_leg(n=60000,seed=0):
    """Points of a rounded cushion (a squashed sphere, one smooth piece) and of a leg standing at a crease below it."""
    r=np.random.default_rng(seed);d=r.normal(size=(n,3));d/=np.linalg.norm(d,axis=1,keepdims=True)
    cushion=d*[300,300,120];normal=d/[300,300,120];normal/=np.linalg.norm(normal,axis=1,keepdims=True)
    a=r.uniform(0,2*np.pi,n//6);h=r.uniform(-400,-130,n//6);leg=np.column_stack([20*np.cos(a),20*np.sin(a),h]);leg_n=np.column_stack([np.cos(a),np.sin(a),0*a])
    return np.vstack([cushion,leg]),np.vstack([normal,leg_n]),len(cushion)

class OnePerSurface(unittest.TestCase):
    def setUp(self):
        self.p,self.n,self.k=cushion_and_leg();self.labels=np.zeros(len(self.p),np.int32);self.labels[self.k:]=1    # fabric cushion, wood leg
        self.streak=np.flatnonzero((np.abs(self.p[:,0])<25)&(self.p[:,1]<-200)&(np.arange(len(self.p))<self.k));self.labels[self.streak]=1
    def test_a_stray_of_the_leg_colour_on_the_cushion_becomes_fabric(self):
        out,changed=SC.one_per_surface(self.labels,self.p,self.n,np.zeros(len(self.p),bool),600.,soft=[0])
        self.assertEqual(int((out[self.streak]!=0).sum()),0);self.assertEqual(changed,len(self.streak))
        self.assertTrue((out[self.k:]==1).all())            # the leg meets the cushion at a crease and stays wood
    def test_photographed_texels_keep_their_material(self):
        keep=np.zeros(len(self.p),bool);keep[self.streak]=True
        out,changed=SC.one_per_surface(self.labels,self.p,self.n,keep,600.,soft=[0]);self.assertEqual(changed,0);self.assertTrue((out==self.labels).all())
    def test_hard_panels_keep_drawn_details(self):
        out,changed=SC.one_per_surface(self.labels,self.p,self.n,np.zeros(len(self.p),bool),600.,soft=[]);self.assertEqual(changed,0)

if __name__=='__main__':unittest.main()
