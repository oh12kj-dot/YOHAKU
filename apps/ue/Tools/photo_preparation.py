"""Retain real photograph detail for texture projection independently of shape conditioning."""
from pathlib import Path
import hashlib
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

# One generation reuses each cut-out instead of repeating it for photo analysis, shape preparation, material
# analysis and texture projection (ADR-041). Keyed by pixels and box.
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
def cutout(image,profile,box=None):
    """Foreground cut-out of an RGB image (BiRefNet, ADR-043). `box` limits it to one product in a furnished room."""
    import segmentation
    key=f'birefnet|{list(box) if box else None}|'+_pixels_key(image);hit=_recall(key)
    if hit is not None:return hit[0].copy(),dict(hit[1])
    result=segmentation.remove(image,profile,box),dict(segmenter='BiRefNet',box=list(box) if box else None)
    _remember(key,(result[0].copy(),dict(result[1])))
    return result

def texture_inputs(photos,out,profile):
    images={};records=[]
    for row in photos:
        path=Path(out)/row['file']
        with path.open('rb') as f:sha=hashlib.file_digest(f,'sha256').hexdigest()
        if sha!=row['sha256']:raise ValueError('表面投影の元写真が変更されています。')
        with Image.open(path) as original:
            rgba,segmentation=cutout(ImageOps.exif_transpose(original).convert('RGB'),profile,row.get('cutBox'))
        images[row['id']],preparation=normalized_foreground(rgba,1024)
        records.append(dict(id=row['id'],sourceSha256=sha,preparation=preparation,segmentation=segmentation))
    return images,records
