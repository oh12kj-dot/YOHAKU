"""Fetch approved model files from Hugging Face at a pinned revision, resume, verify SHA-256. State in fetch-state.json."""
import json,urllib.request,hashlib,os,subprocess,sys,time
B='C:/AI/App_Dev/YOHAKU/local-models/bench/';C='C:/AI/ComfyUI_windows_portable/ComfyUI/models/'
L=[('Comfy-Org/BiRefNet','background_removal/birefnet.safetensors',C+'background_removal/birefnet.safetensors'),
('Comfy-Org/Depth-Anything-3','geometry_estimation/depth_anything_3_base.safetensors',C+'geometry_estimation/depth_anything_3_base.safetensors'),
('Comfy-Org/MoGe','geometry_estimation/moge_3_vitl_fp16.safetensors',C+'geometry_estimation/moge_3_vitl_fp16.safetensors'),
('Comfy-Org/sam3.1','checkpoints/sam3.1_multiplex_fp16.safetensors',C+'checkpoints/sam3.1_multiplex_fp16.safetensors'),
('Qwen/Qwen3-VL-4B-Instruct-GGUF','Qwen3VL-4B-Instruct-Q8_0.gguf',B+'qwen3vl-4b/Qwen3VL-4B-Instruct-Q8_0.gguf'),
('unsloth/Qwen3.5-4B-GGUF','Qwen3.5-4B-Q8_0.gguf',B+'qwen35-4b/Qwen3.5-4B-Q8_0.gguf'),('unsloth/Qwen3.5-4B-GGUF','mmproj-F16.gguf',B+'qwen35-4b/mmproj-F16.gguf'),
('unsloth/Qwen3.5-9B-GGUF','mmproj-F16.gguf',B+'qwen35-9b/mmproj-F16.gguf'),('unsloth/Qwen3.5-9B-GGUF','Qwen3.5-9B-Q4_K_M.gguf',B+'qwen35-9b/Qwen3.5-9B-Q4_K_M.gguf'),
('google/gemma-4-12B-it-qat-q4_0-gguf','mmproj-gemma-4-12b-it-qat-q4_0.gguf',B+'gemma4-12b/mmproj-gemma-4-12b-it-qat-q4_0.gguf'),('google/gemma-4-12B-it-qat-q4_0-gguf','gemma-4-12b-it-qat-q4_0.gguf',B+'gemma4-12b/gemma-4-12b-it-qat-q4_0.gguf'),
('unsloth/Qwen3.6-35B-A3B-GGUF','mmproj-F16.gguf',B+'qwen36-35b/mmproj-F16.gguf'),('unsloth/Qwen3.6-35B-A3B-GGUF','Qwen3.6-35B-A3B-UD-IQ4_XS.gguf',B+'qwen36-35b/Qwen3.6-35B-A3B-UD-IQ4_XS.gguf'),
('unsloth/Qwen3.5-9B-GGUF','Qwen3.5-9B-Q8_0.gguf',B+'qwen35-9b/Qwen3.5-9B-Q8_0.gguf'),
('unsloth/gemma-4-26B-A4B-it-GGUF','mmproj-F16.gguf',B+'gemma4-26b/mmproj-F16.gguf'),('unsloth/gemma-4-26B-A4B-it-GGUF','gemma-4-26B-A4B-it-UD-Q4_K_M.gguf',B+'gemma4-26b/gemma-4-26B-A4B-it-UD-Q4_K_M.gguf'),
('Comfy-Org/TRELLIS.2','clip_vision/dino_v3_vit_l.safetensors',C+'clip_vision/dino_v3_vit_l.safetensors'),('Comfy-Org/TRELLIS.2','vae/trellis_2_shape_vae_bf16.safetensors',C+'vae/trellis_2_shape_vae_bf16.safetensors'),('Comfy-Org/TRELLIS.2','vae/trellis_2_texture_vae_bf16.safetensors',C+'vae/trellis_2_texture_vae_bf16.safetensors'),('Comfy-Org/TRELLIS.2','diffusion_models/trellis_2_int8_convrot.safetensors',C+'diffusion_models/trellis_2_int8_convrot.safetensors'),
('Comfy-Org/Pixal3D','clip_vision/dino_v3_L_naf_fp32.safetensors',C+'clip_vision/dino_v3_L_naf_fp32.safetensors'),('Comfy-Org/Pixal3D','diffusion_models/pixal3d_multiview_int8_convrot.safetensors',C+'diffusion_models/pixal3d_multiview_int8_convrot.safetensors')]
S=os.path.dirname(os.path.abspath(__file__))+'/fetch-state.json';state=json.load(open(S)) if os.path.exists(S) else {}
meta={}
for r,f,d in L:
    if state.get(d,{}).get('ok') and os.path.exists(d):continue
    if r not in meta:
        sha=json.load(urllib.request.urlopen(f'https://huggingface.co/api/models/{r}',timeout=60))['sha']
        meta[r]=(sha,{x['path']:x for x in json.load(urllib.request.urlopen(f'https://huggingface.co/api/models/{r}/tree/{sha}?recursive=true',timeout=60))})
    sha,t=meta[r];x=t[f];oid=x['lfs']['oid'];os.makedirs(os.path.dirname(d),exist_ok=True);part=d+'.part'
    for k in range(6):
        if os.path.exists(part) and os.path.getsize(part)>=x['size']:break
        subprocess.run(['curl','-sSL','--fail','--retry','4','-C','-','-o',part,f'https://huggingface.co/{r}/resolve/{sha}/{f}'])
    with open(part,'rb') as h:got=hashlib.file_digest(h,'sha256').hexdigest()
    ok=got==oid
    if ok:os.replace(part,d)
    state[d]=dict(ok=ok,repo=r,revision=sha,file=f,size=x['size'],sha256=got);json.dump(state,open(S,'w'),indent=1)
    print(time.strftime('%H:%M:%S'),'OK' if ok else 'HASH MISMATCH',round(x['size']/1e9,1),d,flush=True)
print('done')
