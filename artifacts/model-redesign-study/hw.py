import time,os,sys,numpy as np,torch
# memory bandwidth decides the speed of weights kept in RAM; PCIe and disk decide load times
a=np.random.rand(2**27//2).astype(np.float64);b=np.empty_like(a)
t=time.time();[np.copyto(b,a) for _ in range(5)];print('RAM copy GB/s (read+write)',round(2*5*a.nbytes/1e9/(time.time()-t),1))
x=torch.empty(2**29,dtype=torch.uint8,pin_memory=True);torch.cuda.synchronize();t=time.time();[x.cuda(non_blocking=True) for _ in range(6)];torch.cuda.synchronize();print('PCIe to GPU GB/s',round(6*x.numel()/1e9/(time.time()-t),1))
g=torch.empty(2**28,dtype=torch.float32,device='cuda');h=torch.empty_like(g);torch.cuda.synchronize();t=time.time();[h.copy_(g) for _ in range(20)];torch.cuda.synchronize();print('VRAM copy GB/s (read+write)',round(2*20*g.numel()*4/1e9/(time.time()-t),1))
del g,h;p='C:/AI/ComfyUI_windows_portable/ComfyUI/models/diffusion_models/qwen_image_2.1_int8_convrot.safetensors'
t=time.time();n=0
with open(p,'rb',buffering=0) as f:
    while n<4e9:
        c=f.read(2**26)
        if not c:break
        n+=len(c)
print('disk read GB/s (may include cache)',round(n/1e9/(time.time()-t),2));print('VRAM free GB',torch.cuda.mem_get_info()[0]/1e9)
