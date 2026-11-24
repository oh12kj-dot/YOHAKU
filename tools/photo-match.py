"""Render a generated model through each registered photo camera and measure it against that photo.

usage: photo-match.py FOLDER OUT.png        (FOLDER from surface-detail-study.py: mesh.json, base-color.png,
                                            camera-fit-diagnostics.json, texture-photos.npz)
Metrics per accepted camera (photo canvas pixels, converted to mm with the listed width):
  iou            silhouette intersection over union
  boundaryMm     mean symmetric distance between the two outlines
  colorDeltaE    median CIELAB difference of 8-px-blurred colour inside both masks (photo includes lighting)
  detailCorr     correlation of high-pass luminance inside both masks (are grain/creases/gaps where the photo has them)
  textureContrast high-pass luminance strength of the render relative to the photo (1 = same, independent of position)
"""
from pathlib import Path
import json,sys
import numpy as np
from PIL import Image,ImageDraw
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'apps/ue/Tools'));sys.path.insert(0,str(root/'local-runtime/triposr_packages'))
from scipy.ndimage import gaussian_filter,distance_transform_edt,binary_erosion
from photo_camera import project
import importlib.util
spec=importlib.util.spec_from_file_location('sdr',root/'tools/surface-detail-render.py');sdr=importlib.util.module_from_spec(spec);spec.loader.exec_module(sdr)

def lab(rgb):
    c=np.where(rgb>.04045,((rgb+.055)/1.055)**2.4,rgb/12.92)
    xyz=c@np.array([[.4124,.3576,.1805],[.2126,.7152,.0722],[.0193,.1192,.9505]]).T/np.array([.95047,1.,1.08883])
    f=np.where(xyz>.008856,np.cbrt(xyz),7.787*xyz+16/116)
    return np.stack([116*f[...,1]-16,500*(f[...,0]-f[...,1]),200*(f[...,1]-f[...,2])],-1)

def render_through(folder,camera,size):
    m=json.loads((folder/'mesh.json').read_text(encoding='utf-8'))
    v=np.array(m['vertices'],float).reshape(-1,3);f=np.array(m['triangles'],np.int64).reshape(-1,3);uv=np.array(m['uvs'],float).reshape(-1,2)
    xy,z=project(v,camera)
    face,bary=sdr.raster(np.column_stack([xy,-z]),f,uv,size)
    base=np.asarray(Image.open(folder/'base-color.png').convert('RGB'),np.float32)/255;h,w=base.shape[:2]
    hit=face>=0;p=np.sum(uv[f[face[hit]]]*bary[hit][:,:,None],1)
    img=np.ones((size,size,3),np.float32)
    img[hit]=base[np.clip((p[:,1]*(h-1)).astype(int),0,h-1),np.clip((p[:,0]*(w-1)).astype(int),0,w-1)]
    return img,hit

def measure(folder):
    folder=Path(folder);photos=np.load(folder/'texture-photos.npz')
    # CAMERAS=<folder>: take registrations from another run of the same shape (needed for hold-out views).
    import os
    cams=json.loads((Path(os.environ.get('CAMERAS',folder))/'camera-fit-diagnostics.json').read_text(encoding='utf-8'))
    job=json.loads((folder/'job.json').read_text(encoding='utf-8-sig'));width=job['source']['dimensions']['widthMm']
    rows=[];sheets=[]
    for c in cams:
        if not c.get('accepted') or 'camera' not in c or c['id'] not in photos:continue
        photo=photos[c['id']];photo=photo[:,::-1] if c.get('mirrored') else photo;size=photo.shape[0];target=photo[:,:,3]>.5
        img,hit=render_through(folder,c['camera'],size)
        ys,xs=np.where(target);mm=width/max(1,np.ptp(xs)) if c['view'] in ('front','back') else None
        edge=lambda m:m&~binary_erosion(m)
        dt_t=distance_transform_edt(~edge(target));dt_r=distance_transform_edt(~edge(hit))
        boundary=(dt_t[edge(hit)].mean()+dt_r[edge(target)].mean())/2
        both=target&hit&binary_erosion(target,iterations=4)
        blur=lambda a:gaussian_filter(a,(8,8,0))
        de=np.linalg.norm(lab(blur(photo[:,:,:3]))-lab(blur(img)),axis=-1)[both]
        lum=lambda a:a@np.array([.2126,.7152,.0722])
        hp=lambda a:lum(a)-gaussian_filter(lum(a),3)
        a,b=hp(photo[:,:,:3])[both],hp(img)[both]
        corr=float(np.corrcoef(a,b)[0,1]) if a.std()>0 and b.std()>0 else 0.
        contrast=float(b.std()/max(a.std(),1e-6))   # texture strength vs the photo (1 = same; position-free)
        row=dict(id=c['id'][:6]+('~m' if c.get('mirrored') else ''),view=c['view'],iou=round(float(np.sum(target&hit)/np.sum(target|hit)),4),
                 boundaryPx=round(float(boundary),2),boundaryMm=round(float(boundary*mm),1) if mm else None,
                 colorDeltaE=round(float(np.median(de)),1),detailCorr=round(corr,3),textureContrast=round(contrast,2))
        rows.append(row)
        over=np.where(target[:,:,None],photo[:,:,:3],1.)*.5+.5;over[edge(target)]=[1,0,0];over[edge(hit)]=[0,0,1]
        sheet=np.concatenate([np.where(target[:,:,None],photo[:,:,:3],1.),img,over],1)
        sheets.append((row,Image.fromarray(np.uint8(np.clip(sheet,0,1)*255))))
    return rows,sheets

if __name__=='__main__':
    folder,out=sys.argv[1:3];rows,sheets=measure(folder)
    canvas=Image.new('RGB',(max(s.width for _,s in sheets)//2,sum(s.height//2+24 for _,s in sheets)),'white');d=ImageDraw.Draw(canvas);y=0
    for row,s in sheets:
        d.text((8,y+6),json.dumps(row),(0,0,0));canvas.paste(s.resize((s.width//2,s.height//2)),(0,y+24));y+=s.height//2+24
    canvas.save(out);print(json.dumps(rows))
