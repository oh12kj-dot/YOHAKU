"""nmap.py product... : raw TRELLIS.2 512 mesh -> remesh 256 -> 50k -> UV -> baked tangent normal map; times, checks, close-ups."""
import sys,os,time,json,math
W=os.path.dirname(os.path.abspath(__file__));C='C:/AI/ComfyUI_windows_portable/ComfyUI';sys.path[:0]=[C,W];argv=sys.argv;sys.argv=['x'];os.chdir(C)
sys.path.append('C:/AI/App_Dev/YOHAKU/local-runtime/triposr_packages')
import torch,numpy as np,comfy_extras.nodes_mesh_postprocess as MP,trimesh
from PIL import Image
from zoom import zoom,mesh,panel
os.chdir(W);R=int(os.environ.get('RES','2048'))
VIEW=dict(psf=[('全体',35,20,0,0,.62),('電源',0,5,-.02,-.175,.075),('縫い目',35,15,0.,.12,.22)])
DEF=[('全体',35,20,0,0,.62),('拡大',35,20,0,0,.4)]
def vnorm(v,t):
    fn=torch.linalg.cross(v[t[:,1]]-v[t[:,0]],v[t[:,2]]-v[t[:,0]]);n=torch.zeros_like(v)
    for j in range(3):n.index_add_(0,t[:,j],fn)
    return torch.nn.functional.normalize(n,dim=1)
def pick(v,t,view,N):
    az,el,cx,cy,h=view;z,e=math.radians(az),math.radians(el);M=torch.tensor([[math.cos(z),0,-math.sin(z)],[-math.sin(z)*math.sin(e),math.cos(e),-math.cos(z)*math.sin(e)],[math.sin(z)*math.cos(e),math.sin(e),math.cos(z)*math.cos(e)]],device='cuda')
    c=(v@M.T)[t].mean(1);t=t[((c[:,0]-cx).abs()<h*1.4)&((c[:,1]-cy).abs()<h*1.4)]
    a=torch.linalg.cross(v[t[:,1]]-v[t[:,0]],v[t[:,2]]-v[t[:,0]]).norm(dim=1).double().cumsum(0);i=torch.searchsorted(a,torch.rand(N,device='cuda').double()*a[-1]).clamp(max=len(t)-1);r=torch.rand(N,2,device='cuda');s=r[:,:1].sqrt()
    return t[i],torch.cat([1-s,s*(1-r[:,1:]),s*r[:,1:]],1)
I=lambda x,f,b:(x[f]*b[...,None]).sum(1)
nz=lambda x:torch.nn.functional.normalize(x,dim=-1)
rec={}
with torch.inference_mode():
    for p in argv[1:]:
        v,n,t=mesh(f'gen/nm/{p}.npz');c=(v.max(0).values+v.min(0).values)/2;r={}
        s=float((v-c).abs().max())
        def T(k,fn):
            torch.cuda.synchronize();t0=time.time();x=fn();torch.cuda.synchronize();r[k]=round(time.time()-t0,1);return x
        V,F,_=T('remesh',lambda:MP.remesh_narrow_band_dc(v,t,resolution=256,scale=259/256,center=torch.zeros(3,device='cuda'),colors=None,band=1.,project_back=.9,qef=False,sign_mode='udf',drop_inverted_components=True,drop_enclosed_components=True))
        o=T('decimate',lambda:MP.qem_decimate_simplify(V,F,50000,colors=None,config=MP.QEMConfig()));a,b=o[0].float(),o[1].long();del V,F
        g=trimesh.Trimesh(a.cpu().numpy(),b.cpu().numpy(),process=False);r.update(faces=len(b),watertight=bool(g.is_watertight),volume=round(float(g.volume),4),components=len(g.split(only_watertight=False)))
        vm,ix,uv=T('unwrap',lambda:MP._uv_unwrap(a,b,'pec',R,4,0.));uv=uv.copy();uv[:,1]=1-uv[:,1]
        lv=a[torch.from_numpy(vm.astype(np.int64)).cuda()];lf=torch.from_numpy(ix.astype(np.int64)).cuda().reshape(-1,3);uvt=torch.from_numpy(uv.astype(np.float32)).cuda();r.update(verts=len(lv),uvMin=float(uv.min()),uvMax=float(uv.max()))
        ln=vnorm(a,b)[torch.from_numpy(vm.astype(np.int64)).cuda()];ln,tan=MP._vertex_tangents_for_item(lv,lf,uvt,ln,'cuda')
        maps={}
        from scipy.ndimage import median_filter
        e=np.sort(np.concatenate([g.faces[:,[0,1]],g.faces[:,[1,2]],g.faces[:,[2,0]]]),1);_,cnt=np.unique(e,axis=0,return_counts=True);r.update(openEdges=int((cnt==1).sum()),nonManifoldEdges=int((cnt>2).sum()))
        bake=lambda R:MP._bake_normal_map(v,t,n,lv.cpu().numpy(),lf.cpu().numpy().astype(np.uint32),uv.astype(np.float32),ln,tan,R,cage_distance=.005,ignore_backfaces=True)
        base=T('bake2048',lambda:bake(2048));big=T('bake4096',lambda:bake(4096))
        from scipy.ndimage import label,find_objects
        med=lambda x,k:np.stack([median_filter(x[...,j],k) for j in range(3)],-1)
        down=lambda x:x.reshape(2048,2,2048,2,3).mean((1,3))
        def speck(x,mx,thr=12,k=9):
            y=med(x,k);u,w=x*2-1,y*2-1;c=(u*w).sum(-1)/np.maximum(np.linalg.norm(u,axis=-1)*np.linalg.norm(w,axis=-1),1e-6)
            L,nl=label(c<math.cos(math.radians(thr)),np.ones((3,3)));ok=np.zeros(nl+1,bool)
            for j,o in enumerate(find_objects(L)):ok[j+1]=max(o[0].stop-o[0].start,o[1].stop-o[1].start)<=mx
            z=x.copy();q=ok[L];z[q]=y[q];return z
        maps=dict(raw=base);maps['4096→2048']=down(big);maps['4096中央値5→2048']=T('b4med5',lambda:down(med(big,5)))
        for k,x in maps.items():Image.fromarray(np.uint8(np.clip(x,0,1)*255)).save(f'gen/nm/{p}-{list(maps).index(k)}.png')
        # app-style normal encoded to 8 bit, sampled bilinearly
        rows=[]
        for lab,*w in VIEW.get(p,DEF):
            w=[w[0],w[1],w[2],w[3],w[4]];
            if lab!='電源' and lab!='縫い目':pass
            lab2=[];im=[]
            f,bb=pick(v,t,w,3000000);lab2.append(f'{lab} 元 {len(t)/1e4:.0f}万');im.append(zoom(I(v,f,bb),nz(I(n,f,bb)),*w,S=700))
            f,bb=pick(lv,lf,w,2500000);P=I(lv,f,bb);N=nz(I(ln,f,bb));lab2.append('5万');im.append(zoom(P,N,*w,S=700))
            Tn=I(tan[:,:3],f,bb);Tn=nz(Tn-N*(Tn*N).sum(1,keepdim=True));hd=I(tan[:,3:4],f,bb).sign();B=torch.linalg.cross(N,Tn)*hd;u=I(uvt,f,bb)
            for k,mp in maps.items():
                x=torch.from_numpy(np.uint8(np.clip(mp,0,1)*255).astype(np.float32)/255).cuda().permute(2,0,1)[None]
                q=torch.nn.functional.grid_sample(x,(u*2-1)[None,None],mode='bilinear',align_corners=False,padding_mode='border')[0,:,0].T*2-1
                M=nz(Tn*q[:,:1]+B*q[:,1:2]+N*q[:,2:]);lab2.append('5万+法線 '+k);im.append(zoom(P,M,*w,S=700))
            rows.append((lab2,im))
        panel(rows,f'gen/nm/{p}-cmp.png',460);rec[p]=r;print(p,json.dumps(r),flush=True);del v,n,t;torch.cuda.empty_cache()
json.dump(rec,open('gen/nm/nmap.json','w'),indent=1)
