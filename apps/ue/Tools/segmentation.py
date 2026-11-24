"""Furniture cut-outs. BiRefNet decides the outline; a box limits it to the product when other furniture is in view."""
import numpy as np
from PIL import Image
import comfy_runtime
_model=None

def _birefnet(profile):
    global _model
    if _model is None:
        comfy_runtime.start(profile)
        from comfy.bg_removal_model import load
        _model=load(str(comfy_runtime.verified_path(profile,'segmenter')))
    return _model

def mask(image,profile,box=None,margin=.06):
    """Foreground alpha (H,W float 0..1) for an RGB image. `box` = [x0,y0,x1,y1] pixels of the product."""
    import torch
    model=_birefnet(profile);w,h=image.size
    if box is None:region=[0,0,w,h]
    else:
        pad=margin*max(box[2]-box[0],box[3]-box[1])
        region=[int(max(0,box[0]-pad)),int(max(0,box[1]-pad)),int(min(w,np.ceil(box[2]+pad))),int(min(h,np.ceil(box[3]+pad)))]
    crop=np.asarray(image.crop(region),np.float32)/255
    with torch.inference_mode():alpha=model.encode_image(torch.from_numpy(crop)[None])[0].float().cpu().numpy()
    full=np.zeros((h,w),np.float32);full[region[1]:region[3],region[0]:region[2]]=np.clip(alpha,0,1)
    return full

def remove(image,profile,box=None):
    rgba=image.convert('RGBA');rgba.putalpha(Image.fromarray(np.uint8(np.round(mask(image,profile,box)*255))));return rgba

def release():
    global _model
    _model=None;comfy_runtime.release()
