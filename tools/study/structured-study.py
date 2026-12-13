"""ADR-028 study: outline agreement of current generated meshes vs structured-part meshes on the same photos.

usage: structured-study.py OUT SPECS.json [--only PREFIX ...]
SPECS.json: {"<job prefix>": {"spec": {...}}}   (spec may also come from structured_reading output)
Read-only on the user's job folders; everything is written below OUT.
"""
import json,os,sys,time
from pathlib import Path
root=Path(__file__).resolve().parents[2];sys.path.insert(0,str(root/'apps/ue/Tools'))
rt=json.load(open(os.environ['LOCALAPPDATA']+'/Yohaku/LocalGeneration/runtime.json',encoding='utf-8-sig'))
sys.path.insert(0,rt['triposrPackages']);sys.path.insert(0,rt['simplificationPackages']);os.environ['U2NET_HOME']=rt['segmentationModelRoot']
import numpy as np,rembg
from PIL import Image,ImageOps
import multiview_photos as mp
from structured_parts import build
from mesh_photo_camera import fit_mesh

FRAMES={'front':0,'left':90,'back':180,'right':270}
def rotate(v,deg):
    a=np.deg2rad(deg);c,s=np.cos(a),np.sin(a)
    return v@np.array([[c,-s,0],[s,c,0],[0,0,1]]).T

def canvas(rgb,mask,size=1024,fill=870):
    ys,xs=np.where(mask);crop=np.dstack([rgb,mask*255])[ys.min():ys.max()+1,xs.min():xs.max()+1].astype(np.uint8)
    im=Image.fromarray(crop,'RGBA');im.thumbnail((fill,fill),Image.LANCZOS)
    c=Image.new('RGBA',(size,size),(255,255,255,0));c.paste(im,((size-im.width)//2,(size-im.height)//2))
    return np.asarray(c,np.float32)/255

def evaluation_photos(job_dir,source,variant,session):
    """Uncut studio photos of the selected finish, with the frame(s) to try."""
    photos=json.load(open(job_dir/'photo-selection.json',encoding='utf-8'))['photos'];rows=[];reference=None
    for r in sorted(photos,key=lambda r:r.get('url')!=variant['imageUrl']):
        if not r.get('file') or not (job_dir/r['file']).exists():continue
        with Image.open(job_dir/r['file']) as im:rgb=np.asarray(ImageOps.exif_transpose(im).convert('RGB'))
        mask=np.asarray(rembg.remove(Image.fromarray(rgb),session=session))[:,:,3]>200
        if mask.sum()<500:continue
        ys,xs=np.where(mask);h,w=mask.shape;m=max(2,min(h,w)*.005)
        review=dict(cutEdges=int(xs.min()<=m)+int(xs.max()>=w-1-m)+int(ys.min()<=m)+int(ys.max()>=h-1-m),**mp.silhouette_measures(mask,rgb))
        main=r.get('url')==variant['imageUrl']
        if main:reference=review
        a=r.get('assessment') or {}
        if not main and (review['cutEdges'] or review['backgroundDeviation']>mp.STUDIO_BACKGROUND_DEVIATION or a.get('same_finish') is not True or not mp.finish_color_match(reference,review)):continue
        if review['cutEdges']:continue
        prop=mp.studio_proportion(source,review)
        view=a.get('view') if r.get('eligible') else None
        frames=['left','right'] if prop=='side' else ['back'] if view=='back' else ['front'] if view=='front' or main else ['front','back']
        rows.append(dict(id=r['id'],main=main,eligible=bool(r.get('eligible')),proportion=prop,frames=frames,photo=canvas(rgb,mask)))
    return rows

def score(photo,v,f,frames):
    best=None
    for name in frames:
        r=fit_mesh(photo,rotate(v,FRAMES[name]),f,max_seconds=20)
        m=r.get('metrics') or {}
        row=dict(frame=name,iou=m.get('iou',0.),meanBoundary=m.get('meanBoundary',99.),accepted=r['accepted'],azimuth=r.get('azimuthDegrees'))
        if best is None or row['iou']>best['iou']:best=row
    return best

def main():
    out=Path(sys.argv[1]);out.mkdir(parents=True,exist_ok=True)
    specs=json.loads(Path(sys.argv[2]).read_text(encoding='utf-8'))
    only=sys.argv[sys.argv.index('--only')+1:] if '--only' in sys.argv else list(specs)
    session=rembg.new_session('u2netp',providers=['CPUExecutionProvider'])
    jobs=Path(os.environ['LOCALAPPDATA'])/'Yohaku/Models/jobs';report={}
    for prefix in only:
        job_dir=next(p for p in jobs.iterdir() if p.name.startswith(prefix))
        job=json.load(open(job_dir/'job.json',encoding='utf-8'));source=job['source']
        variant=next(v for v in source['variants'] if v['id']==job['variantId'])
        d=source['dimensions'];size=(d['widthMm'],d['depthMm'],d['heightMm'])
        mesh=json.load(open(job_dir/'mesh.json',encoding='utf-8'))
        current=(np.array(mesh['vertices'],float).reshape(-1,3),np.array(mesh['triangles'],np.int64).reshape(-1,3))
        started=time.perf_counter();sv,sf,_,_=build(specs[prefix]['spec'],size);build_seconds=time.perf_counter()-started
        np.savez(out/f'{prefix}-structured.npz',vertices=sv,faces=sf)
        rows=[]
        for p in evaluation_photos(job_dir,source,variant,session):
            rows.append(dict(id=p['id'][:6],main=p['main'],eligible=p['eligible'],proportion=p['proportion'],
                current=score(p['photo'],*current,p['frames']),structured=score(p['photo'],sv,sf,p['frames'])))
            c,s=rows[-1]['current'],rows[-1]['structured']
            print(prefix,rows[-1]['id'],'main' if p['main'] else '    ',p['frames'],f"current IoU {c['iou']:.3f} bd {c['meanBoundary']:.2f} | structured IoU {s['iou']:.3f} bd {s['meanBoundary']:.2f}",flush=True)
        mean=lambda k,m:float(np.mean([r[k][m] for r in rows])) if rows else None
        report[prefix]=dict(name=source['name'],size=size,photos=rows,buildSeconds=build_seconds,
            meanIoU=dict(current=mean('current','iou'),structured=mean('structured','iou')),
            meanBoundary=dict(current=mean('current','meanBoundary'),structured=mean('structured','meanBoundary')))
        print('==',prefix,report[prefix]['meanIoU'],report[prefix]['meanBoundary'],flush=True)
    (out/'report.json').write_text(json.dumps(report,indent=1,ensure_ascii=False),encoding='utf-8')
if __name__=='__main__':main()
