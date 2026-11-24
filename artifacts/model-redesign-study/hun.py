import sys,os,time
W=os.path.dirname(os.path.abspath(__file__));C='C:/AI/ComfyUI_windows_portable/ComfyUI';sys.path[:0]=[C,W];argv=sys.argv;sys.argv=['x'];os.chdir(C)
import torch,numpy as np,comfy.sd,comfy.model_management as mm,nodes
from PIL import Image,ImageDraw,ImageFont
from comfy_extras.nodes_hunyuan3d import Hunyuan3Dv2ConditioningMultiView,EmptyLatentHunyuan3Dv2,VAEDecodeHunyuan3D,VoxelToMesh
from comfy_extras.nodes_model_advanced import ModelSamplingAuraFlow
from render3d import splat,load
os.makedirs(W+'/gen/hun',exist_ok=True)
with torch.inference_mode():
    l=comfy.sd.load_checkpoint_guess_config('C:/AI/App_Dev/YOHAKU/local-models/Hunyuan3D-2mv/model.fp16.safetensors',output_vae=True,output_clip=False,output_clipvision=True);M=ModelSamplingAuraFlow().patch_aura(l[0],1.0)[0]
    for s in argv[1:]:
        t,n=s.split('/');t0=time.time();torch.cuda.reset_peak_memory_stats()
        im=np.asarray(Image.open(f'{W}/gen/{t}/{n}-input.png').convert('RGB').resize((470,470)),float);k=(im.sum(2)>0)[...,None];im=Image.fromarray(np.uint8(np.where(k,im,255)));c=Image.new('RGB',(512,512),'white');c.paste(im,(21,21))
        e=nodes.CLIPVisionEncode().encode(l[3],torch.from_numpy(np.asarray(c,np.float32)/255)[None],'center')[0];p,q=Hunyuan3Dv2ConditioningMultiView.execute(front=e).result
        x=nodes.KSampler().sample(M,42,30,5.0,'euler','normal',p,q,EmptyLatentHunyuan3Dv2.execute(3072,1)[0],1.0)[0];vx=VAEDecodeHunyuan3D.execute(l[2],x,8000,256).result[0];m=VoxelToMesh.execute(vx,'surface net',.6).result[0]
        np.savez(f'{W}/gen/hun/{n}.npz',v=m.vertices[0].cpu().numpy(),f=m.faces[0].cpu().numpy());print(n,round(time.time()-t0,1),'s',round(torch.cuda.max_memory_allocated()/1e9,1),'GB',len(m.faces[0]),flush=True)
