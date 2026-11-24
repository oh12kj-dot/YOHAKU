"""Standalone software render, same camera/light for generated mesh comparisons."""
from pathlib import Path
import json,sys,numpy as np
for package in ['triposr_packages','python_packages']:
 sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'local-runtime'/package))
from PIL import Image,ImageDraw
from numba import njit

@njit
def raster(p,f,uv,texture,shade,size):
 color=np.full((size,size,3),245.,np.float64);depth=np.full((size,size),-1e20)
 for i in range(len(f)):
  ids=f[i];a,b,c=p[ids[0]],p[ids[1]],p[ids[2]]
  den=(b[1]-c[1])*(a[0]-c[0])+(c[0]-b[0])*(a[1]-c[1])
  if abs(den)<1e-8:continue
  for y in range(max(0,int(min(a[1],b[1],c[1]))),min(size-1,int(max(a[1],b[1],c[1]))+1)+1):
   for x in range(max(0,int(min(a[0],b[0],c[0]))),min(size-1,int(max(a[0],b[0],c[0]))+1)+1):
    wa=((b[1]-c[1])*(x-c[0])+(c[0]-b[0])*(y-c[1]))/den
    wb=((c[1]-a[1])*(x-c[0])+(a[0]-c[0])*(y-c[1]))/den;wc=1-wa-wb
    if min(wa,wb,wc)<0:continue
    z=wa*a[2]+wb*b[2]+wc*c[2]
    if z<=depth[y,x]:continue
    u=wa*uv[ids[0],0]+wb*uv[ids[1],0]+wc*uv[ids[2],0];v=wa*uv[ids[0],1]+wb*uv[ids[1],1]+wc*uv[ids[2],1]
    tx=min(texture.shape[1]-1,max(0,int(u*(texture.shape[1]-1))));ty=min(texture.shape[0]-1,max(0,int(v*(texture.shape[0]-1))))
    depth[y,x]=z;color[y,x]=texture[ty,tx,:3]*shade[i]
 return np.minimum(color,255).astype(np.uint8)

def render(folder,size=700,camera_direction=None):
 folder=Path(folder);m=json.loads((folder/'mesh.json').read_text(encoding='utf-8'));v=np.array(m['vertices']);f=np.array(m['triangles']).reshape(-1,3);uv=np.array(m['uvs'])
 camera=np.array([1.25,2.2,1.35] if camera_direction is None else camera_direction,dtype=float);camera/=np.linalg.norm(camera);right=np.cross(camera,[0,1,0] if abs(camera[2])>.99 else [0,0,1]);right/=np.linalg.norm(right);up=np.cross(right,camera)
 xy=np.column_stack([v@right,-v@up]);scale=(size*.76)/max(np.ptp(xy,axis=0));xy=(xy-(xy.max(0)+xy.min(0))/2)*scale+size/2
 p=np.column_stack([xy,v@camera]);n=np.cross(v[f[:,1]]-v[f[:,0]],v[f[:,2]]-v[f[:,0]]);n/=np.maximum(np.linalg.norm(n,axis=1,keepdims=True),1e-10)
 light=np.array([1,2,4.]);light/=np.linalg.norm(light);shade=.6+.4*np.maximum(n@light,0)
 return Image.fromarray(raster(p,f,uv,np.asarray(Image.open(folder/'base-color.png')),shade,size))
if __name__=='__main__':
 a,b,target=sys.argv[1:4]
 if '--axes' in sys.argv:
  canvas=Image.new('RGB',(1800,1260),'#f5f5f5');draw=ImageDraw.Draw(canvas)
  for i,(label,view) in enumerate([('FRONT',[0,1,0]),('SIDE',[1,0,0]),('TOP',[0,0,1])]):
   for j,folder in enumerate([a,b]):canvas.paste(render(folder,600,view),(i*600,j*630+30));draw.text((i*600+15,j*630+10),('BEFORE / ' if j==0 else 'AFTER / ')+label,(20,20,20))
 else:
  canvas=Image.new('RGB',(1400,750),'#f5f5f5');canvas.paste(render(a),(0,40));canvas.paste(render(b),(700,40));draw=ImageDraw.Draw(canvas);draw.text((25,15),'BEFORE - same generated shape',(20,20,20));draw.text((725,15),'AFTER - calibrated photo projection',(20,20,20))
 canvas.save(target)
