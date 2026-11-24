import sys,os,json,time
W=os.path.dirname(os.path.abspath(__file__));C='C:/AI/ComfyUI_windows_portable/ComfyUI';sys.path[:0]=[C,W];argv=sys.argv;sys.argv=[argv[0]];os.chdir(C)
import torch,numpy as np
from PIL import Image,ImageDraw
import comfy_extras.nodes_mesh_postprocess as MP,comfy_api.latest as A
from comfy_api.latest import Types
from render3d import splat
def sample(v,f,n):
    fn=torch.linalg.cross(v[f[:,1]]-v[f[:,0]],v[f[:,2]]-v[f[:,0]]);vn=torch.zeros_like(v)
    for j in range(3):vn.index_add_(0,f[:,j],fn)
    vn=torch.nn.functional.normalize(vn,dim=1);a=fn.norm(dim=1).double().cumsum(0);i=torch.searchsorted(a,torch.rand(n,device=v.device).double()*a[-1]).clamp(max=len(f)-1)
    r=torch.rand(n,2,device=v.device);s=r[:,:1].sqrt();b=torch.cat([1-s,s*(1-r[:,1:]),s*r[:,1:]],1);t=f[i]
    return (v[t]*b[...,None]).sum(1),torch.nn.functional.normalize((vn[t]*b[...,None]).sum(1),dim=1)
def bound(F):
    e=torch.cat([F[:,[0,1]],F[:,[1,2]],F[:,[2,0]]]).sort(1).values;_,c=torch.unique(e,dim=0,return_counts=True);return int((c==1).sum()),int((c>2).sum())
out=argv[1];cfg=json.loads(argv[2]);rows=[]
with torch.inference_mode():
    for spec in argv[3:]:
        tag,n=spec.split('/');d=np.load(f'{W}/gen/{tag}/{n}.npz');v=torch.from_numpy(d['v']).cuda().float();f=torch.from_numpy(d['f']).cuda().long()
        T=[];L=[]
        def show(V,F,l):
            a,nn=sample(V,F,1500000)
            for az,el in ((35,18),(215,18)):T.append(splat(a,nn,None,az,el,S=1000,out=420));L.append(l)
        show(v,f,f'raw {len(f):,}')
        torch.cuda.reset_peak_memory_stats();t=time.time();res=cfg['resolution'];k={a:b for a,b in cfg.items() if a!='resolution'}
        V,F,_=MP.remesh_narrow_band_dc(v,f,resolution=res,scale=(res+3*k.get('band',1.))/res,center=torch.zeros(3,device='cuda'),colors=None,**k);F=F.long();tr=time.time()-t
        print(n,'remesh',len(F),round(tr,1),'s',round(torch.cuda.max_memory_allocated()/1e9,1),'GB','open/nonmanifold edges',bound(F),flush=True);show(V,F,f'remesh {len(F):,} {tr:.0f}s')
        for tg in (200000,50000,20000):
            t=time.time();o=MP.qem_decimate_simplify(V,F,tg,colors=None,config=MP.QEMConfig());q,qf=o[0],o[1].long();s=time.time()-t;print('  ',tg,len(qf),round(s,1),'s',bound(qf),flush=True);show(q,qf,f'{len(qf):,} {s:.0f}s')
        rows.append((T,L));del v,f,V,F;torch.cuda.empty_cache()
s=Image.new('RGB',(420*len(rows[0][0]),444*len(rows)),'white');dr=ImageDraw.Draw(s)
for r,(T,L) in enumerate(rows):
    for j,x in enumerate(T):s.paste(x,(420*j,444*r+24));dr.text((420*j+6,444*r+6),L[j],(0,0,0))
s.save(f'{W}/gen/{out}')
