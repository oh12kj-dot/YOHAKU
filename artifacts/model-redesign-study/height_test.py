"""Can a parts model with known size register every phone photo? isnet mask inside the AI box + EXIF focal length + 6-dof silhouette fit."""
import sys,json,time,os
sys.path[:0]=['C:/AI/App_Dev/YOHAKU/local-runtime/triposr_packages','C:/AI/App_Dev/YOHAKU/local-runtime/python_packages']
import numpy as np
from PIL import Image,ImageOps,ExifTags
import onnxruntime as ort
from numba import njit
from scipy.optimize import minimize
T=os.path.dirname(os.path.abspath(__file__))
boxes=json.load(open(T+'/q4b-1024.json'))['photos']
S=ort.InferenceSession('C:/AI/App_Dev/YOHAKU/local-models/triposr/segmentation/isnet-general-use.onnx',providers=['CPUExecutionProvider'])
def isnet(im):
    a=np.asarray(im.resize((1024,1024),Image.BILINEAR),np.float32);a=a/max(a.max(),1e-6)-.5
    o=S.run(None,{S.get_inputs()[0].name:a.transpose(2,0,1)[None].astype(np.float32)})[0][0,0];o=(o-o.min())/(np.ptp(o)+1e-9)
    return np.asarray(Image.fromarray(np.uint8(o*255)).resize(im.size,Image.BILINEAR))>127
# parts model (the analytic table), real handedness: undo the registration's mirrored x by swapping it back for a right-handed frame
m=json.load(open('C:/Users/oh12k/AppData/Local/Yohaku/Models/study-analytic-6cc824db74235689be8ce5114c54c62f/mesh.json'))
V=np.array(m['vertices'],float).reshape(-1,3);F=np.array(m['triangles']).reshape(-1,3);V=V-[0,0,300]
@njit
def fill(p,f,ok,n):
    out=np.zeros((n,n),np.uint8)
    for i in range(len(f)):
        a,b,c=f[i]
        if not(ok[a] and ok[b] and ok[c]):continue
        x0,y0,x1,y1,x2,y2=p[a,0],p[a,1],p[b,0],p[b,1],p[c,0],p[c,1];den=(y1-y2)*(x0-x2)+(x2-x1)*(y0-y2)
        if abs(den)<1e-9:continue
        for y in range(max(0,int(min(y0,y1,y2))),min(n-1,int(max(y0,y1,y2))+1)+1):
            for x in range(max(0,int(min(x0,x1,x2))),min(n-1,int(max(x0,x1,x2))+1)+1):
                wa=((y1-y2)*(x-x2)+(x2-x1)*(y-y2))/den;wb=((y2-y0)*(x-x2)+(x0-x2)*(y-y2))/den
                if wa>=0 and wb>=0 and wa+wb<=1:out[y,x]=1
    return out
def pose(q):
    az,el,roll,d,cx,cy=q;n=np.array([np.sin(az)*np.cos(el),np.cos(az)*np.cos(el),np.sin(el)])
    # right-handed frame, z up: camera at n*d looks along -n
    r=np.cross([0,0,1.],n);r/=np.linalg.norm(r);u=np.cross(n,r)
    c,s=np.cos(roll),np.sin(roll);return n,c*r+s*u,-s*r+c*u
N=160
def project(q,foc,scale):
    n,r,u=pose(q);z=q[3]-V@n;ok=z>50;z=np.maximum(z,50)
    return np.column_stack([q[4]+foc*(V@r)/z,q[5]-foc*(V@u)/z])*scale,ok
def run(num):
    im=ImageOps.exif_transpose(Image.open(f'C:/Users/oh12k/Desktop/IMG_{num}.jpeg')).convert('RGB')
    ex=Image.open(f'C:/Users/oh12k/Desktop/IMG_{num}.jpeg').getexif();sub=ex.get_ifd(0x8769);f35=sub.get(41989)
    W,H=im.size;im.thumbnail((1280,1280));w,h=im.size
    foc=f35/43.267*np.hypot(w,h) if f35 else None
    b=np.array(boxes[str(num)]['box'][0]['bbox'])/1000*[w,h,w,h];pad=.04*max(b[2]-b[0],b[3]-b[1]);box=[int(max(0,b[0]-pad)),int(max(0,b[1]-pad)),int(min(w,b[2]+pad)),int(min(h,b[3]+pad))]
    full=isnet(im);crop=np.zeros((h,w),bool);crop[box[1]:box[3],box[0]:box[2]]=isnet(im.crop(box))
    L=max(w,h);sc=N/L;tgt=np.asarray(Image.fromarray(np.uint8(crop*255)).resize((int(w*sc),int(h*sc)),Image.BOX))>127
    t=np.zeros((N,N),np.uint8);t[:tgt.shape[0],:tgt.shape[1]]=tgt
    valid=np.zeros((N,N),bool);valid[:tgt.shape[0],:tgt.shape[1]]=True
    def cost(q):
        if not(200<q[3]<6000 and 0<q[2]+1.6 and -.2<q[1]<1.5):return 1.5
        p,ok=project(q,foc,sc)
        if not ok.all():return 1.4
        o=fill(p,F,ok,N)*valid;u=np.sum((o|t)>0);return 1-np.sum((o&t)>0)/max(u,1)
    return dict(im=im,w=w,h=h,foc=foc,sc=sc,t=t,valid=valid,num=num)
V0=V.copy()+[0,0,300]
def shape(H):
    v=V0.copy();legs=v[:,2]<496;v[legs,2]=v[legs,2]*(H-104)/496;v[~legs,2]+=H-600;v[:,2]-=H/2;return v
def fit_one(D,H,fs=1.,starts=None):
    global V
    V=shape(H);foc=D['foc']*fs;w,h=D['w'],D['h']
    def cost(q):
        if not(200<q[3]<6000 and -.2<q[1]<1.5):return 1.5
        p,ok=project(q,foc,D['sc'])
        if not ok.all():return 1.4
        o=fill(p,F,ok,N)*D['valid'];return 1-np.sum((o&D['t'])>0)/max(np.sum((o|D['t'])>0),1)
    c=[(cost([az,el,0.,d,w/2,h/2]),[az,el,0.,d,w/2,h/2]) for az in np.deg2rad(np.arange(0,360,15)) for el in np.deg2rad([10,25,40,55]) for d in (900,1300,1900)]
    c.sort(key=lambda x:x[0]);best=(9,None)
    for _,q in c[:8]:
        r=minimize(cost,q,method='Nelder-Mead',options=dict(maxiter=600,initial_simplex=np.vstack([q]+[np.array(q)+np.eye(6)[i]*[.15,.12,.06,150,w*.04,h*.04] for i in range(6)])))
        r=minimize(cost,r.x,method='Nelder-Mead',options=dict(maxiter=400))
        if r.fun<best[0]:best=(r.fun,r.x)
    return 1-best[0],best[1]
D=[run(n) for n in (3600,3601,3602,3603)]
for H in (560,600,640,680,700,720,740,760,800):
    r=[fit_one(d,H)[0] for d in D];print('height',H,'IoU',[round(x,3) for x in r],'mean',round(float(np.mean(r)),4),flush=True)
for fs in (.9,1.1):
    r=[[round(fit_one(d,H,fs)[0],3) for d in D] for H in (600,700,740)];print('focal x',fs,[(H,x,round(float(np.mean(x)),4)) for H,x in zip((600,700,740),r)],flush=True)
