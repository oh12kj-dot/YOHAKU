"""render3d.py TAG product.. : even, smooth-shaded views of generated meshes (area-weighted vertex normals, supersampled)."""
import sys,os,json,math
W=os.path.dirname(os.path.abspath(__file__))
import torch,numpy as np
from PIL import Image
def splat(v,n,col,az,el,S=1200,out=400):
    # z-buffered point splat of vertices and face centres: no triangle aliasing
    z,e=math.radians(az),math.radians(el);R=torch.tensor([[math.cos(z),0,-math.sin(z)],[-math.sin(z)*math.sin(e),math.cos(e),-math.cos(z)*math.sin(e)],[math.sin(z)*math.cos(e),math.sin(e),math.cos(z)*math.cos(e)]],device=v.device,dtype=v.dtype)
    c=(v.max(0).values+v.min(0).values)/2;r=torch.linalg.norm(v.max(0).values-v.min(0).values)/2;p=(v-c)@R.T/r;m=n@R.T
    x=((p[:,0]*.5+.5)*(S-1)).round().long();y=((.5-p[:,1]*.5)*(S-1)).round().long();buf=torch.full((S*S,),-9.,device=v.device);ids=[]
    for dx in (0,1):
        for dy in (0,1):
            i=((y+dy).clamp(0,S-1)*S+(x+dx).clamp(0,S-1));buf.scatter_reduce_(0,i,p[:,2],'amax');ids.append(i)
    sh=torch.zeros(S*S,3,device=v.device);w=torch.zeros(S*S,1,device=v.device);L=torch.tensor([-.35,.55,.75],device=v.device);L=L/L.norm()
    k=(m@L).abs()[:,None]*.75+.2;val=(k*col if col is not None else k.expand(-1,3)*.85)
    for i in ids:
        near=p[:,2]>buf[i]-.006;sh.index_add_(0,i[near],val[near]);w.index_add_(0,i[near],torch.ones_like(val[near][:,:1]))
    im=torch.where(w>0,sh/w.clamp(min=1),torch.ones_like(sh)).reshape(S,S,3).clamp(0,1).cpu().numpy();return Image.fromarray(np.uint8(im*255)).resize((out,out),Image.LANCZOS)
def load(f,dev='cuda'):
    d=np.load(f);v=torch.from_numpy(d['v']).to(dev).float();t=torch.from_numpy(d['f']).to(dev).long();fn=torch.linalg.cross(v[t[:,1]]-v[t[:,0]],v[t[:,2]]-v[t[:,0]]);n=torch.zeros_like(v)
    for j in range(3):n.index_add_(0,t[:,j],fn)
    return v,torch.nn.functional.normalize(n,dim=1),d
if __name__=='__main__':
    tag=sys.argv[1]
    for nm in sys.argv[2:]:
        v,n,d=load(f'{W}/gen/{tag}/{nm}.npz');T=[Image.open(f'{W}/gen/{tag}/{nm}-input.png').resize((400,400))]+[splat(v,n,None,a,e) for a,e in ((0,5),(40,20),(215,20),(90,5))];s=Image.new('RGB',(2000,400))
        for j,x in enumerate(T):s.paste(x,(400*j,0))
        s.save(f'{W}/gen/{tag}/{nm}-r.png')
