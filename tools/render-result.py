"""render-result.py JOB [JOB ...] : pictures of a finished job (mesh.json + maps): the shape photo's own angle beside the photo, and four sides.
Uses the maps exactly as the app does: UV V down, normal map green along +V, tangent frame of GeneratedMeshFrames.cpp."""
from pathlib import Path
import sys,json
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'apps/ue/Tools'));sys.path.append(str(ROOT/'local-runtime/triposr_packages'));sys.path.append(str(ROOT/'local-runtime/python_packages'))
import numpy as np,torch
from PIL import Image,ImageDraw,ImageFont
from photo_camera import basis,project
from surface_normals import frames
F=ImageFont.truetype('C:/Windows/Fonts/meiryo.ttc',18)
def tex(a):return torch.from_numpy(np.asarray(a,np.float32)/255).cuda().reshape(a.size[1],a.size[0],-1).permute(2,0,1)[None]
def sample(t,u):return torch.nn.functional.grid_sample(t,(u*2-1)[None,None],mode='bilinear',align_corners=False,padding_mode='border')[0,:,0].T
class Model:
    def __init__(s,folder):
        m=json.loads((folder/'mesh.json').read_text(encoding='utf-8'));s.v=np.array(m['vertices']);s.f=np.array(m['triangles']).reshape(-1,3);s.glass=np.zeros(len(s.f),bool);s.glass[m.get('glass',[])]=True;s.uv=np.array(m['uvs']);n,t,b=frames(s.v,s.f,s.uv)
        g=lambda x:torch.from_numpy(np.asarray(x,np.float32)).cuda();s.V,s.F,s.UV,s.N,s.T,s.B=g(s.v),torch.from_numpy(s.f).cuda(),g(s.uv),g(n),g(t),g(b)
        s.base=tex(Image.open(folder/'base-color.png').convert('RGB'));s.nm=tex(Image.open(folder/'normal.png').convert('RGB'));s.rough=tex(Image.open(folder/'roughness.png').convert('L'))
    def points(s,N=6000000):
        f=s.F[torch.from_numpy(~s.glass).cuda()];a=torch.linalg.cross(s.V[f[:,1]]-s.V[f[:,0]],s.V[f[:,2]]-s.V[f[:,0]]).norm(dim=1).double().cumsum(0);torch.manual_seed(0)
        i=torch.searchsorted(a,torch.rand(N,device='cuda').double()*a[-1]).clamp(max=len(f)-1);r=torch.rand(N,2,device='cuda');q=r[:,:1].sqrt();b=torch.cat([1-q,q*(1-r[:,1:]),q*r[:,1:]],1)
        I=lambda x:(x[f[i]]*b[...,None]).sum(1);nz=lambda x:torch.nn.functional.normalize(x,dim=1)
        u=I(s.UV);n=nz(I(s.N));t=I(s.T);t=nz(t-n*(t*n).sum(1,keepdim=True));w=I(s.B);w=nz(w-n*(w*n).sum(1,keepdim=True));m=sample(s.nm,u)*2-1
        return I(s.V),nz(t*m[:,:1]+w*m[:,1:2]+n*m[:,2:]),n,sample(s.base,u)
def draw(P,N,C,cam,S,light,flat=False,G=None):
    if G is not None:
        # Back faces are not drawn (thin boards: the far side is within the depth tolerance).
        k=((torch.tensor(np.array(cam['target'])+np.array(cam['normal'])*cam['distance'],device='cuda',dtype=torch.float32)-P)*G).sum(1)>0;P,N,C=P[k],N[k],C[k]
    R=torch.tensor(np.array([cam['right'],cam['up'],cam['normal']]),device='cuda',dtype=torch.float32);q=(P-torch.tensor(cam['target'],device='cuda',dtype=torch.float32))@R.T
    z=cam['distance']-q[:,2];x=cam['center'][0]+cam['focal']*q[:,0]/z;y=cam['center'][1]-cam['focal']*q[:,1]/z
    k=(x>=1)&(x<S-2)&(y>=1)&(y<S-2);x,y,z,C,n=x[k].round().long(),y[k].round().long(),z[k],C[k],N[k]
    buf=torch.full((S*S,),1e9,device='cuda');ids=[(y+b)*S+(x+a) for a in (0,1) for b in (0,1)]
    for i in ids:buf.scatter_reduce_(0,i,z,'amin')
    if flat:val=C
    else:
        L=torch.tensor(light,device='cuda',dtype=torch.float32);L=L/L.norm();toward=R[2];lit=(n@L).clamp(0,1)*.75+.25*(.5+.5*n[:,2])+.12*(n@toward).clamp(0,1);val=C*lit[:,None]
    sh=torch.zeros(S*S,3,device='cuda');w=torch.zeros(S*S,1,device='cuda');tol=min(float(cam['distance']),3*float((P.amax(0)-P.amin(0)).max()))*.0012
    for i in ids:
        g=z<buf[i]+tol;sh.index_add_(0,i[g],val[g]);w.index_add_(0,i[g],torch.ones_like(val[g][:,:1]))
    return Image.fromarray(np.uint8(torch.where(w>0,sh/w.clamp(min=1),torch.ones_like(sh)).reshape(S,S,3).clamp(0,1).cpu().numpy()*255))
def orbit(v,az,el,S):
    n,r,u=basis(az,el,0);c=(v.max(0)+v.min(0))/2;rad=np.linalg.norm(np.ptp(v,axis=0))/2;d=rad*6
    return dict(target=c,normal=n,right=r,up=u,distance=d,focal=S*.48/rad*d*.93,center=[S/2,S/2])
def sheet(folder,S=640):
    folder=Path(folder);m=Model(folder);P,N,G,C=m.points();T=[]
    photos=json.loads((folder/'camera-fit-diagnostics.json').read_text(encoding='utf-8'));main=photos[0];sys_photo=Image.open(folder/json.loads((folder/'manifest.json').read_text(encoding='utf-8'))['inputs']['photos'][0]['processedFile']).resize((S,S))
    bg=Image.new('RGB',(S,S),'white');bg.paste(sys_photo,(0,0),sys_photo);T.append(('写真',bg))
    if main.get('camera'):
        cam=dict(main['camera']);k=S/1024;cam['focal']*=k;cam['center']=[c*k for c in cam['center']];light=np.array(cam['normal'])*.6+np.array(cam['right'])*-.4+np.array([0,0,.7])
        T.append(('同じ角度（色のみ）',draw(P,N,C,cam,S,light,True,G)));T.append(('同じ角度（光あり）',draw(P,N,C,cam,S,light,False,G)));T.append(('形だけ（法線あり）',draw(P,N,torch.full_like(C,.75),cam,S,light,False,G)))
    for name,az,el in (('右前',35,18),('左前',-35,18),('後ろ',180,15),('上',0,70)):
        cam=orbit(m.v,az,el,S);light=np.array(cam['normal'])*.6+np.array(cam['right'])*-.4+np.array([0,0,.7]);T.append((name,draw(P,N,C,cam,S,light,False,G)))
    s=Image.new('RGB',(S*4,(S+26)*((len(T)+3)//4)),'white');d=ImageDraw.Draw(s)
    for i,(t,im) in enumerate(T):s.paste(im,((i%4)*S,(i//4)*(S+26)+26));d.text(((i%4)*S+6,(i//4)*(S+26)+2),folder.name+' '+t,(0,0,0),font=F)
    s.save(folder/'sheet.png');return s
if __name__=='__main__':
    for j in sys.argv[1:]:
        with torch.inference_mode():sheet(j)
