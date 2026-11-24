"""Retain real photograph detail for texture projection independently of shape conditioning."""
from pathlib import Path
import hashlib,os
import numpy as np
from PIL import Image,ImageOps

def normalized_foreground(rgba,size=1024):
    assert size in (512,1024)
    rgba=rgba.convert('RGBA');alpha=np.asarray(rgba)[:,:,3]
    ys,xs=np.where(alpha>127)
    if len(xs)<100:raise ValueError('写真の前景が不足しています。')
    crop=[int(xs.min()),int(ys.min()),int(xs.max()+1),int(ys.max()+1)]
    cut=rgba.crop(crop);limit=round(size*.85)
    scale=limit/max(cut.size);cut=cut.resize((max(1,round(cut.width*scale)),max(1,round(cut.height*scale))),Image.Resampling.LANCZOS)
    offset=[(size-cut.width)//2,(size-cut.height)//2]
    canvas=Image.new('RGBA',(size,size),(255,255,255,0));canvas.paste(cut,tuple(offset))
    return np.asarray(canvas,dtype=np.float32)/255,dict(cropPixels=crop,canvasPixels=size,foregroundPixels=list(cut.size),offsetPixels=offset)

STAGED_SEGMENTER='isnet-general-use'
_sessions={}
def _session(name):
    import rembg
    if name not in _sessions:_sessions[name]=rembg.new_session(name,providers=['CPUExecutionProvider'])
    return _sessions[name]

# Background removal is deterministic for the same pixels and model (u2netp and IS-Net on the CPU provider give
# bit-identical masks across sessions and threads), so one generation reuses each result instead of repeating it
# for photo analysis, shape preparation, material analysis and texture projection (ADR-041). Keyed by pixels.
import threading
_cut_lock=threading.Lock();_cut_results={};_CUT_LIMIT=64
def _pixels_key(image):
    return f'{image.mode}|{image.size[0]}x{image.size[1]}|'+hashlib.sha256(image.tobytes()).hexdigest()
def _remember(key,value):
    with _cut_lock:
        if len(_cut_results)>=_CUT_LIMIT:_cut_results.pop(next(iter(_cut_results)))
        _cut_results[key]=value
def _recall(key):
    with _cut_lock:return _cut_results.get(key)
def u2netp_remove(image,session=None):
    """rembg u2netp RGBA for an RGB image; `session` lets parallel callers use their own session."""
    import rembg
    key='u2netp|'+_pixels_key(image);hit=_recall(key)
    if hit is not None:return hit.copy()
    rgba=rembg.remove(image,session=session or _session('u2netp'))
    _remember(key,rgba.copy());return rgba

def cutout(image,profile):
    """Foreground cut-out for shape and surface photos (ADR-033). u2netp is reliable on plain studio
    backgrounds (it keeps white panels on white) but loses dark legs against a staged floor. A photo
    whose background is not plain is re-cut with IS-Net when that model is installed; never downloaded here."""
    import rembg
    os.environ['U2NET_HOME']=profile['segmentationModelRoot']
    key='cutout|'+str(profile['segmentationModelRoot'])+'|'+_pixels_key(image);hit=_recall(key)
    if hit is not None:return hit[0].copy(),dict(hit[1])
    rgba=u2netp_remove(image)
    mask=np.asarray(rgba)[:,:,3]>127;background=np.asarray(image,np.float32)[~mask]
    deviation=float(np.median(np.abs(background-np.median(background,0)).sum(1))) if len(background)>=100 else 0.
    from multiview_photos import STUDIO_BACKGROUND_DEVIATION
    staged_model=Path(profile['segmentationModelRoot'])/(STAGED_SEGMENTER+'.onnx')
    if deviation>STUDIO_BACKGROUND_DEVIATION and staged_model.is_file():
        result=rembg.remove(image,session=_session(STAGED_SEGMENTER)),dict(segmenter=STAGED_SEGMENTER,backgroundDeviation=deviation)
    else:
        result=rgba,dict(segmenter='u2netp',backgroundDeviation=deviation)
    _remember(key,(result[0].copy(),dict(result[1])))
    return result

def texture_inputs(photos,out,profile):
    images={};records=[]
    for row in photos:
        path=Path(out)/row['file']
        with path.open('rb') as f:sha=hashlib.file_digest(f,'sha256').hexdigest()
        if sha!=row['sha256']:raise ValueError('表面投影の元写真が変更されています。')
        with Image.open(path) as original:
            rgba,segmentation=cutout(ImageOps.exif_transpose(original).convert('RGB'),profile)
        images[row['id']],preparation=normalized_foreground(rgba,1024)
        records.append(dict(id=row['id'],sourceSha256=sha,preparation=preparation,segmentation=segmentation))
    return images,records
