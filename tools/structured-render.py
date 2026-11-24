"""Shaded orthographic comparison sheet (painter's algorithm, flat shading). Study aid only.

usage: structured-render.py OUT.png LABEL=mesh.(json|npz) ...   mesh.json is the app's mm mesh; npz has vertices/faces.
Views per mesh: front, three-quarter front-left, side.
"""
import json,sys
from pathlib import Path
import numpy as np
from PIL import Image,ImageDraw

def load(path):
    """Returns vertices, faces and optional per-face RGB from the app mesh's UVs + base-color.png beside it."""
    if path.endswith('.json'):
        m=json.load(open(path,encoding='utf-8'));v=np.array(m['vertices'],float).reshape(-1,3);f=np.array(m['triangles'],np.int64).reshape(-1,3)
        tex=Path(path).with_name('base-color.png');colors=None
        if tex.exists() and m.get('uvs'):
            img=np.asarray(Image.open(tex).convert('RGB'),float);uv=np.array(m['uvs'],float).reshape(-1,2)[f].mean(1)
            h,w=img.shape[:2];colors=img[np.clip(((1-uv[:,1])*(h-1)).astype(int),0,h-1),np.clip((uv[:,0]*(w-1)).astype(int),0,w-1)]
        return v,f,colors
    d=np.load(path);return d['vertices'],d['faces'],None

def view(v,f,azimuth,elevation,size=300,colors=None):
    a,e=np.deg2rad([azimuth,elevation])
    forward=np.array([-np.sin(a)*np.cos(e),-np.cos(a)*np.cos(e),-np.sin(e)])   # camera looks toward -forward... from +y side at az 0
    right=np.array([np.cos(a),-np.sin(a),0.]);up=np.cross(right,-forward)
    p=v-v.mean(0);x=p@right;y=p@up;depth=p@(-forward)
    s=(size-20)/max(np.ptp(x),np.ptp(y));X=(x-x.min())*s+10+(size-20-np.ptp(x)*s)/2;Y=size-10-(y-y.min())*s-(size-20-np.ptp(y)*s)/2
    tri=v[f];n=np.cross(tri[:,1]-tri[:,0],tri[:,2]-tri[:,0]);n/=np.maximum(np.linalg.norm(n,axis=1,keepdims=True),1e-12)
    light=np.array([.4,.8,.6]);light/=np.linalg.norm(light)
    shade=np.clip(.25+.75*np.abs(n@light),0,1)
    facing=n@(-forward)
    order=np.argsort(depth[f].mean(1))
    img=Image.new('RGB',(size,size),'white');d=ImageDraw.Draw(img)
    for i in order:
        if facing[i]<0:continue
        a_,b_,c_=f[i]
        fill=tuple(int(c*(.45+.55*shade[i])) for c in colors[i]) if colors is not None else (int(60+180*shade[i]),)*3
        d.polygon([(X[a_],Y[a_]),(X[b_],Y[b_]),(X[c_],Y[c_])],fill=fill)
    return img

def main():
    out=sys.argv[1];rows=[]
    for arg in sys.argv[2:]:
        label,path=arg.split('=',1);v,f,c=load(path)
        tiles=[view(v,f,0,8,colors=c),view(v,f,-35,20,colors=c),view(v,f,-90,5,colors=c)]
        row=Image.new('RGB',(900,320),'white');ImageDraw.Draw(row).text((5,3),label,fill='black')
        for i,t in enumerate(tiles):row.paste(t,(i*300,18))
        rows.append(row)
    sheet=Image.new('RGB',(900,320*len(rows)),'white')
    for i,r in enumerate(rows):sheet.paste(r,(0,i*320))
    sheet.save(out)
if __name__=='__main__':main()
