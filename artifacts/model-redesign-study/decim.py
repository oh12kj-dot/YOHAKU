"""How far can faces be cut before the shape visibly changes? distance (mm) to the uncut 1024 mesh, time, and views."""
import sys,os,json,time
W=os.path.dirname(os.path.abspath(__file__));C='C:/AI/ComfyUI_windows_portable/ComfyUI';sys.path[:0]=[C,W];argv=sys.argv;sys.argv=[argv[0]];os.chdir(C)
import torch,numpy as np
from PIL import Image,ImageDraw
from scipy.spatial import cKDTree
import comfy_extras.nodes_mesh_postprocess as MP
from render3d import splat
WIDTH=dict(psf=1500,kaino=740,tron=1350,flymee=1180,kruki=970,sala=1168,lunam=800)
def sample(v,f,n):
    fn=torch.linalg.cross(v[f[:,1]]-v[f[:,0]],v[f[:,2]]-v[f[:,0]]);vn=torch.zeros_like(v)
    for j in range(3):vn.index_add_(0,f[:,j],fn)
    vn=torch.nn.functional.normalize(vn,dim=1);a=fn.norm(dim=1).cumsum(0);i=torch.searchsorted(a,torch.rand(n,device=v.device)*a[-1]).clamp(max=len(f)-1)
    r=torch.rand(n,2,device=v.device);s=r[:,:1].sqrt();b=torch.cat([1-s,s*(1-r[:,1:]),s*r[:,1:]],1);t=f[i]
    return (v[t]*b[...,None]).sum(1),torch.nn.functional.normalize((vn[t]*b[...,None]).sum(1),dim=1)
res={};rows=[]
with torch.inference_mode():
    for spec in argv[1:]:
        tag,n=spec.split('/')
        R=None;T=[Image.open(f'{W}/gen/{tag}/{n}-input.png').resize((400,400))];L=['photo']
        for src in (tag,):
            d=np.load(f'{W}/gen/{src}/{n}.npz');v=torch.from_numpy(d['v']).cuda().float();f=torch.from_numpy(d['f']).cuda().long()
            mm=WIDTH[n]/float((v.max(0).values-v.min(0).values).max())
            if R is None:p,nr=sample(v,f,1500000);tree=cKDTree(p.cpu().numpy());R=nr.cpu().numpy();PP=p.cpu().numpy()
            for t in (0,200000,50000,20000,5000):
                if t:
                    torch.cuda.reset_peak_memory_stats();t0=time.time();o=MP.qem_decimate_simplify(v,f,t,colors=None,config=MP.QEMConfig());V,F=o[0],o[1];sec=time.time()-t0
                else:V,F,sec=v,f,0
                q,_=sample(V,F,150000);q=q.cpu().numpy();_,i=tree.query(q,workers=4);e=np.abs(((q-PP[i])*R[i]).sum(1))*mm
                a,nn=sample(V,F,1500000);key=f'{src}/{n}/{len(F)}';res[key]=dict(target=t,faces=len(F),sec=round(sec,1),mean=round(float(e.mean()),2),p95=round(float(np.percentile(e,95)),2),p99=round(float(np.percentile(e,99)),2));print(key,res[key],flush=True)
                if t in(0,50000,20000,5000):T.append(splat(a,nn.to(a),None,40,20,S=900));L.append(f'{src} {len(F):,}')
            del v,f;torch.cuda.empty_cache()
        s=Image.new('RGB',(400*len(T),424),'white');dr=ImageDraw.Draw(s)
        for j,x in enumerate(T):s.paste(x,(400*j,24));dr.text((400*j+6,6),L[j],(0,0,0))
        s.save(f'{W}/gen/dec-{n}.png');json.dump(res,open(W+'/gen/dec.json','w'),indent=1)
