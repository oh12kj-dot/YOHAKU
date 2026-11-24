import sys,os,math;sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import torch,numpy as np
from PIL import Image,ImageDraw,ImageFont
def zoom(v,n,az,el,cx,cy,h,S=700,light=(-.35,.55,.75),ref=None):
    """orthographic close-up: window centre (cx,cy) and half size h in units of the mesh's own largest half-extent"""
    z,e=math.radians(az),math.radians(el);R=torch.tensor([[math.cos(z),0,-math.sin(z)],[-math.sin(z)*math.sin(e),math.cos(e),-math.cos(z)*math.sin(e)],[math.sin(z)*math.cos(e),math.sin(e),math.cos(z)*math.cos(e)]],device=v.device,dtype=v.dtype)
    p=v@R.T;k=((p[:,0]-cx).abs()<h)&((p[:,1]-cy).abs()<h);p=p[k];m=n[k]@R.T
    x=(((p[:,0]-cx)/h*.5+.5)*(S-1)).long();y=((.5-(p[:,1]-cy)/h*.5)*(S-1)).long();buf=torch.full((S*S,),-9.,device=v.device)
    off=[(a,b) for a in (-1,0,1) for b in (-1,0,1)];ids=[(y+b).clamp(0,S-1)*S+(x+a).clamp(0,S-1) for a,b in off]
    for i in ids:buf.scatter_reduce_(0,i,p[:,2],'amax')
    L=torch.tensor(light,device=v.device);L=L/L.norm();m=m*torch.sign(m[:,2:]+1e-9);val=((m@L).clamp(0,1)*.8+.12)[:,None].expand(-1,3).contiguous();sh=torch.zeros(S*S,3,device=v.device);w=torch.zeros(S*S,1,device=v.device)
    for i in ids:
        q=p[:,2]>buf[i]-.004;sh.index_add_(0,i[q],val[q]);w.index_add_(0,i[q],torch.ones_like(val[q][:,:1]))
    return Image.fromarray(np.uint8(torch.where(w>0,sh/w.clamp(min=1),torch.ones_like(sh)).reshape(S,S,3).clamp(0,1).cpu().numpy()*255))
def mesh(f):
    d=np.load(f);v=torch.from_numpy(d['v']).cuda().float();t=torch.from_numpy(d['f']).cuda().long();fn=torch.linalg.cross(v[t[:,1]]-v[t[:,0]],v[t[:,2]]-v[t[:,0]]);n=torch.zeros_like(v)
    for j in range(3):n.index_add_(0,t[:,j],fn)
    return v,torch.nn.functional.normalize(n,dim=1),t
F=ImageFont.truetype('C:/Windows/Fonts/meiryo.ttc',22)
def panel(rows,out,U=700):
    s=Image.new('RGB',(U*max(len(r[1]) for r in rows),(U+34)*len(rows)),'white');d=ImageDraw.Draw(s)
    for r,(L,T) in enumerate(rows):
        for j,(l,t) in enumerate(zip(L,T)):s.paste(t.resize((U,U)),(U*j,(U+34)*r+34));d.text((U*j+8,(U+34)*r+3),l,(0,0,0),font=F)
    s.save(out)
if __name__=='__main__':
    V=['512','1024','1024-fp32','1024-24steps','1024-cfg3'];rows=[];A=[];B=[]
    for k in V:
        v,n,t=mesh(f'gen/v1024/psf-{k}.npz');A.append(zoom(v,n,35,15,0.,.12,.22,S=600));B.append(zoom(v,n,0,5,-.02,-.2,.12,S=600));del v,n,t;torch.cuda.empty_cache()
    panel([(V,A),(V,B)],'gen/v1024/cmp.png',420)
