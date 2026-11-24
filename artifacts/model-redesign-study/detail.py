import sys,os,time
W=os.path.dirname(os.path.abspath(__file__));C='C:/AI/ComfyUI_windows_portable/ComfyUI';sys.path[:0]=[C,W];sys.argv=['x'];os.chdir(C)
import torch,numpy as np,math,comfy_extras.nodes_mesh_postprocess as MP
from scipy.spatial import cKDTree
from zoom import zoom,mesh,panel
os.chdir(W)
VIEWS=dict(panel=(0,5,-.02,-.175,.075),quilt=(35,15,0.,.12,.22))
def rot(az,el):
    z,e=math.radians(az),math.radians(el);return torch.tensor([[math.cos(z),0,-math.sin(z)],[-math.sin(z)*math.sin(e),math.cos(e),-math.cos(z)*math.sin(e)],[math.sin(z)*math.cos(e),math.sin(e),math.cos(z)*math.cos(e)]],device='cuda')
def vnorm(v,t):
    fn=torch.linalg.cross(v[t[:,1]]-v[t[:,0]],v[t[:,2]]-v[t[:,0]]);n=torch.zeros_like(v)
    for j in range(3):n.index_add_(0,t[:,j],fn)
    return torch.nn.functional.normalize(n,dim=1)
def samp(v,n,t,view,N=1200000):
    az,el,cx,cy,h=view;R=rot(az,el);q=v@R.T;c=q[t].mean(1);k=((c[:,0]-cx).abs()<h*1.4)&((c[:,1]-cy).abs()<h*1.4);t=t[k]
    a=torch.linalg.cross(v[t[:,1]]-v[t[:,0]],v[t[:,2]]-v[t[:,0]]).norm(dim=1).double().cumsum(0);i=torch.searchsorted(a,torch.rand(N,device='cuda').double()*a[-1]).clamp(max=len(t)-1);r=torch.rand(N,2,device='cuda');s=r[:,:1].sqrt();b=torch.cat([1-s,s*(1-r[:,1:]),s*r[:,1:]],1);f=t[i]
    return (v[f]*b[...,None]).sum(1),torch.nn.functional.normalize((n[f]*b[...,None]).sum(1),dim=1)
rows={k:[] for k in VIEWS};X={}
with torch.inference_mode():
    for src in ('512','1024'):
        v,n,t=mesh(f'gen/v1024/psf-{src}.npz');T={};near={}
        for k,w in VIEWS.items():
            p,m=samp(v,n,t,w,2500000);T[k]=cKDTree(p.cpu().numpy());near[k]=m.cpu().numpy();rows[k].append((f'{src} 元 {len(t)/1e4:.0f}万面',zoom(p,m,*w,S=600)))
        if src=='1024':
            t0=time.time();v,t,_=MP.qem_cluster_decimate(v,t,target_verts=2000000,colors=None);t=t.long();torch.cuda.empty_cache();print('cluster',len(t),round(time.time()-t0,1),flush=True)
            for k,w in VIEWS.items():
                p,m=samp(v,vnorm(v,t),t,w,2500000);rows[k].append((f'1024 間引き {len(t)/1e4:.0f}万',zoom(p,m,*w,S=600)))
        for rm,counts in ((256,(20000,50000,200000)),(512,(200000,1000000))):
            torch.cuda.empty_cache();t0=time.time()
            try:V,Fc,_=MP.remesh_narrow_band_dc(v,t,resolution=rm,scale=(rm+3)/rm,center=torch.zeros(3,device='cuda'),colors=None,band=1.,project_back=.9,qef=False,sign_mode='udf',drop_inverted_components=True,drop_enclosed_components=True)
            except Exception as e:print(src,rm,repr(e)[:100],flush=True);continue
            print(src,'remesh',rm,len(Fc),round(time.time()-t0,1),'s',flush=True)
            for tg in counts:
                t0=time.time();o=MP.qem_decimate_simplify(V,Fc,tg,colors=None,config=MP.QEMConfig());a,b=o[0],o[1].long();nn=vnorm(a,b);print('  ',tg,len(b),round(time.time()-t0,1),'s',flush=True)
                for k,w in VIEWS.items():
                    p,m=samp(a,nn,b,w);rows[k].append((f'{src} 張直{rm} {len(b)/1e4:.0f}万',zoom(p,m,*w,S=600)))
                    if tg in(50000,):
                        _,i=T[k].query(p.cpu().numpy(),workers=4);rows[k].append((f'{src} 張直{rm} {len(b)/1e4:.0f}万+法線',zoom(p,torch.from_numpy(near[k][i]).cuda(),*w,S=600)))
            del V,Fc
        del v,n,t
    import pickle
    pickle.dump(rows,open('gen/v1024/rows.pkl','wb'))
    for k,r in rows.items():
        A=[x for x in r if x[0].startswith('512')];B=[x for x in r if x[0].startswith('1024')]
        panel([([x[0] for x in A],[x[1] for x in A]),([x[0] for x in B],[x[1] for x in B])],f'gen/v1024/detail-{k}.png',380)
