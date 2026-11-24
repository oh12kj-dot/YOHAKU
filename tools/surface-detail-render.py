"""Lit software render of generated models with base colour AND tangent-space normal map. Study aid only.

usage: surface-detail-render.py OUT.png PHOTO_OR_- FOLDER [FOLDER ...]   (one row; photo first if given)
"""
from pathlib import Path
import json,sys,os
import numpy as np
from PIL import Image,ImageOps,ImageDraw
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"local-runtime/triposr_packages"))
from numba import njit

@njit
def raster(p,f,uv,size):
    face=np.full((size,size),-1,np.int64);bary=np.zeros((size,size,3));depth=np.full((size,size),-1e20)
    for i in range(len(f)):
        a,b,c=p[f[i,0]],p[f[i,1]],p[f[i,2]]
        den=(b[1]-c[1])*(a[0]-c[0])+(c[0]-b[0])*(a[1]-c[1])
        if abs(den)<1e-8:continue
        for y in range(max(0,int(min(a[1],b[1],c[1]))),min(size-1,int(max(a[1],b[1],c[1]))+1)+1):
            for x in range(max(0,int(min(a[0],b[0],c[0]))),min(size-1,int(max(a[0],b[0],c[0]))+1)+1):
                wa=((b[1]-c[1])*(x-c[0])+(c[0]-b[0])*(y-c[1]))/den
                wb=((c[1]-a[1])*(x-c[0])+(a[0]-c[0])*(y-c[1]))/den;wc=1-wa-wb
                if wa<0 or wb<0 or wc<0:continue
                z=wa*a[2]+wb*b[2]+wc*c[2]
                if z<=depth[y,x]:continue
                depth[y,x]=z;face[y,x]=i;bary[y,x,0]=wa;bary[y,x,1]=wb;bary[y,x,2]=wc
    return face,bary

def render(folder,size=900,direction=None,crop=None):
    direction=direction or [float(x) for x in os.environ.get("VIEW","0.35,1,0.3").split(",")]
    folder=Path(folder);m=json.loads((folder/'mesh.json').read_text(encoding='utf-8'))
    v=np.array(m['vertices'],float).reshape(-1,3);f=np.array(m['triangles'],np.int64).reshape(-1,3);uv=np.array(m['uvs'],float).reshape(-1,2)
    base=np.asarray(Image.open(folder/'base-color.png').convert('RGB'),np.float32)/255
    nmap=np.asarray(Image.open(folder/'normal.png').convert('RGB'),np.float32)/255*2-1
    cam=np.asarray(direction,float);cam/=np.linalg.norm(cam);right=np.cross(cam,[0,0,1]);right/=np.linalg.norm(right);up=np.cross(right,cam)
    xy=np.column_stack([v@right,-v@up]);scale=size*.9/max(np.ptp(xy,axis=0));xy=(xy-(xy.max(0)+xy.min(0))/2)*scale+size/2
    if crop is not None:xy=(xy-size*np.asarray(crop[:2]))*crop[2]
    face,bary=raster(np.column_stack([xy,v@cam]),f,uv,size)
    hit=face>=0;fi=face[hit];w=bary[hit]
    tri=v[f[fi]];tuv=uv[f[fi]]
    n=np.cross(tri[:,1]-tri[:,0],tri[:,2]-tri[:,0]);n/=np.maximum(np.linalg.norm(n,axis=1,keepdims=True),1e-12)
    e1,e2=tri[:,1]-tri[:,0],tri[:,2]-tri[:,0];d1,d2=tuv[:,1]-tuv[:,0],tuv[:,2]-tuv[:,0]
    r=1/np.where(np.abs(d1[:,0]*d2[:,1]-d2[:,0]*d1[:,1])<1e-12,1e-12,d1[:,0]*d2[:,1]-d2[:,0]*d1[:,1])
    t=(e1*d2[:,1:2]-e2*d1[:,1:2])*r[:,None];b=(e2*d1[:,0:1]-e1*d2[:,0:1])*r[:,None]
    t-=n*np.sum(t*n,1,keepdims=True);t/=np.maximum(np.linalg.norm(t,axis=1,keepdims=True),1e-12)
    b=np.cross(n,t)*np.sign(np.sum(np.cross(n,t)*b,1,keepdims=True))
    p_uv=np.sum(tuv*w[:,:,None],1);h,wd=base.shape[:2]
    # mesh.json stores v already flipped to match PNG rows written top-down.
    ix=np.clip((p_uv[:,0]*(wd-1)).astype(int),0,wd-1);iy=np.clip((p_uv[:,1]*(h-1)).astype(int),0,h-1)
    col=base[iy,ix];tn=nmap[iy,ix]
    if os.environ.get("FLAT"):tn=np.tile([0.,0.,1.],(len(tn),1))
    nn=t*tn[:,0:1]+b*tn[:,1:2]+n*tn[:,2:3];nn/=np.maximum(np.linalg.norm(nn,axis=1,keepdims=True),1e-12)
    light=np.array([-.5,1.,.9]);light/=np.linalg.norm(light)
    shade=.35+.65*np.maximum(nn@light,0)
    if os.environ.get("STUDIO"):
        # Study samples: key + fill + sky, so a side facing away from the key light is not left at 35%.
        fill=np.array([.8,-.6,.4]);fill/=np.linalg.norm(fill)
        shade=.22+.18*(.5+.5*nn[:,2])+.5*np.maximum(nn@light,0)+.25*np.maximum(nn@fill,0)
    if os.environ.get("UNLIT"):shade=np.ones_like(shade)   # texture colour only, like photo-match.py
    img=np.full((size,size,3),1.,np.float32);img[hit]=col*shade[:,None]
    return Image.fromarray(np.uint8(np.clip(img,0,1)*255))

if __name__=='__main__':
    out,photo,*folders=sys.argv[1:];size=900;zoom=None
    if folders and folders[-1].startswith('zoom='):zoom=[float(x) for x in folders.pop()[5:].split(',')]
    tiles=([] if photo=='-' else [ImageOps.contain(Image.open(photo).convert('RGB'),(size,size))])+[render(f,size,crop=zoom) for f in folders]
    canvas=Image.new('RGB',(size*len(tiles),size+30),'white');d=ImageDraw.Draw(canvas)
    for i,(tile,label) in enumerate(zip(tiles,([] if photo=='-' else ['photo'])+[Path(f).name for f in folders])):
        canvas.paste(tile,(i*size,30));d.text((i*size+10,8),label,(0,0,0))
    canvas.save(out)
