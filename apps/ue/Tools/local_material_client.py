"""Isolated photo-conditioned material experiment with the installed local ComfyUI.

Uses loopback only, existing weights and an explicit source ROI. Does not select
or replace a production material automatically. The server is managed separately.
"""
from pathlib import Path
import argparse,hashlib,json,time,urllib.request,urllib.parse,shutil
from PIL import Image,ImageOps

def main():
 p=argparse.ArgumentParser();p.add_argument('source',type=Path);p.add_argument('out',type=Path);p.add_argument('--input-dir',required=True,type=Path);p.add_argument('--comfy-root',required=True,type=Path);p.add_argument('--seed',type=int,default=43);p.add_argument('--endpoint',default='http://127.0.0.1:8191');p.add_argument('--roi',required=True,type=int,nargs=4);args=p.parse_args()
 host=urllib.parse.urlparse(args.endpoint)
 if host.scheme!='http' or host.hostname not in ('127.0.0.1','localhost'):raise ValueError('Only local inference is permitted')
 if args.out.exists():raise ValueError('Study output must be new')
 args.out.mkdir(parents=True);raw=args.source.read_bytes();source_hash=hashlib.sha256(raw).hexdigest()
 with Image.open(args.source) as im:
  im=ImageOps.exif_transpose(im)
  x0,y0,x1,y1=args.roi
  if not (0<=x0<x1<=im.width and 0<=y0<y1<=im.height):raise ValueError('Invalid source crop')
  im.convert('RGB').crop(args.roi).save(args.out/'reference.png')
 name='yohaku-material-'+source_hash[:16]+'.png';shutil.copyfile(args.out/'reference.png',args.input_dir/name)
 stats=json.load(urllib.request.urlopen(args.endpoint+'/system_stats',timeout=30))['system']
 if '--disable-comfy-compiler' not in stats['argv'] or '--disable-all-custom-nodes' not in stats['argv']:raise ValueError('Expected isolated compiler-disabled runtime')
 files={'diffusion':'models/diffusion_models/qwen_image_2.1_turbo_int8_convrot.safetensors','textEncoder':'models/text_encoders/qwen3vl_8b_w4a8.safetensors','vae':'models/vae/qwen_image_2.1_vae_bf16.safetensors'}
 weights={role:dict(file=Path(file).name,sha256=hashlib.file_digest((args.comfy_root/file).open('rb'),'sha256').hexdigest()) for role,file in files.items()}
 implementations={file:hashlib.sha256((args.comfy_root/file).read_bytes()).hexdigest() for file in ['comfy_extras/nodes_qwen.py','comfy/ldm/qwen_image21/model.py','comfy/cli_args.py']}
 runtime=dict(comfyVersion=stats['comfyui_version'],compilerDisabled=True,customNodesDisabled=True,weightsHashedBeforeSubmission=True,weights=weights,implementations=implementations)
 prompt=('Create a photorealistic flat seamless upholstery material base-color texture. '
         'Image 1 is the material reference, not an object to reproduce. Preserve its observed color, '
         'fine irregular mottled pore-like grain and very fine branching pale markings. Extend the same microstructure naturally '
         'over the entire square, with nonuniform organic detail and no repeated grid. '
         'Orthographic flat material swatch, diffuse even illumination, no directional lighting, '
         'no highlights, shadows, coarse wrinkles, folds, raised ridges, embossing, fuzzy pile, perspective, seams, cushion, sofa, furniture, border, text or logo. '
         'This is a PBR albedo texture, not a photograph of a sofa. Opposite edges should tile continuously.')
 graph={
 '1':dict(class_type='UNETLoader',inputs=dict(unet_name='qwen_image_2.1_turbo_int8_convrot.safetensors',weight_dtype='default')),
 '2':dict(class_type='CLIPLoader',inputs=dict(clip_name='qwen3vl_8b_w4a8.safetensors',type='qwen_image',device='default')),
 '3':dict(class_type='VAELoader',inputs=dict(vae_name='qwen_image_2.1_vae_bf16.safetensors')),
 '4':dict(class_type='LoadImage',inputs=dict(image=name)),
 '5':dict(class_type='QwenImage21Cache',inputs=dict(model=['1',0],device='cpu',dtype='int8')),
 '6':dict(class_type='TextEncodeQwenImage21',inputs={'clip':['2',0],'vae':['3',0],'prompt':prompt,'negative_prompt':'','resolution':512,'images.image_1':['4',0]}),
 '7':dict(class_type='RandomNoise',inputs=dict(noise_seed=args.seed)),
 '8':dict(class_type='CFGGuider',inputs=dict(model=['5',0],positive=['6',0],negative=['6',1],cfg=1.)),
 '9':dict(class_type='KSamplerSelect',inputs=dict(sampler_name='euler')),
 '10':dict(class_type='ManualSigmas',inputs=dict(sigmas='1.0, 0.978453, 0.95418, 0.926626, 0.89508, 0.845148, 0.704534, 0.414568, 0.0')),
 '11':dict(class_type='SamplerCustomAdvanced',inputs=dict(noise=['7',0],guider=['8',0],sampler=['9',0],sigmas=['10',0],latent_image=['6',2])),
 '12':dict(class_type='VAEDecode',inputs=dict(samples=['11',0],vae=['3',0])),
 '13':dict(class_type='SaveImage',inputs=dict(images=['12',0],filename_prefix='yohaku-material-study'))}
 write=lambda file,o:(args.out/file).write_text(json.dumps(o,ensure_ascii=False,indent=2),encoding='utf-8')
 write('runtime.json',runtime)
 with Image.open(args.out/'reference.png') as reference:decoded_hash=hashlib.sha256(reference.convert('RGB').tobytes()).hexdigest()
 write('workflow.json',graph);write('source.json',dict(file=str(args.source.resolve()),sha256=source_hash,roiPixels=args.roi,decodedRoiSha256=decoded_hash,decoding='exif-transpose-rgb',referenceSha256=hashlib.sha256((args.out/'reference.png').read_bytes()).hexdigest(),status='experimental-not-approved',physicalScale='unverified'))
 start=time.perf_counter();data=json.dumps(dict(prompt=graph)).encode();request=urllib.request.Request(args.endpoint+'/prompt',data,{'Content-Type':'application/json'})
 try:result=json.load(urllib.request.urlopen(request,timeout=30))
 except urllib.error.HTTPError as e:write('error.json',json.loads(e.read()));raise
 write('submission.json',result);pid=result['prompt_id'];print(json.dumps(dict(promptId=pid,status='submitted')),flush=True)
 while time.perf_counter()-start<1800:
  history=json.load(urllib.request.urlopen(args.endpoint+'/history/'+pid,timeout=30))
  if pid in history:
   row=history[pid];write('history.json',row)
   if row['status']['status_str']!='success':raise RuntimeError('Local material generation failed; see history.json')
   output=row['outputs']['13']['images'][0];query=urllib.parse.urlencode(output)
   (args.out/'generated.png').write_bytes(urllib.request.urlopen(args.endpoint+'/view?'+query,timeout=30).read())
   write('execution.json',dict(seconds=time.perf_counter()-start,promptId=pid,endpoint=args.endpoint,generatedSha256=hashlib.sha256((args.out/'generated.png').read_bytes()).hexdigest(),status='generated-needs-visual-and-3d-review'))
   print(json.dumps(dict(status='generated',seconds=time.perf_counter()-start)),flush=True);return
  time.sleep(2)
 raise TimeoutError('Local material generation exceeded explicit study limit')

if __name__=='__main__':main()
