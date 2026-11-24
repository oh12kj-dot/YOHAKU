"""gen3d.py TAG KIND(trellis|pixal) RES(512|1024|1536) STEPSCALE TEX(0/1) product[:i,j..] ... : whole product from photos with TRELLIS.2 / Pixal3D through ComfyUI's own nodes.
pixal uses the multi-view model; extra photos as  name:photo@azimuth,photo@azimuth ."""
import sys,os,json,time,math
W=os.path.dirname(os.path.abspath(__file__));C='C:/AI/ComfyUI_windows_portable/ComfyUI';sys.path[:0]=[C,W];argv=sys.argv;sys.argv=[argv[0]]+(['--lowvram'] if os.environ.get('LOWVRAM') else []);os.chdir(C)
import torch,numpy as np
from PIL import Image,ImageOps,ImageDraw
import importlib;G=importlib.import_module(os.environ.get('TRUTH','truth'))
import nodes,comfy.sd,comfy.model_management as MM,folder_paths
import comfy_extras.nodes_trellis2 as T2,comfy_extras.nodes_images as NI,comfy_extras.nodes_custom_sampler as CS,comfy_extras.nodes_model_advanced as MA,comfy_extras.nodes_moge as NM,comfy_extras.nodes_mesh_postprocess as MP
tag,kind,res,ss,tex=argv[1],argv[2],int(argv[3]),float(argv[4]),argv[5]=='1';out=f'{W}/gen/{tag}';os.makedirs(out,exist_ok=True)
cat=json.load(open(W+('/catalog2.json' if G.__name__=='truth2' else '/catalog.json'),encoding='utf-8'))
def photo(n,i,e=2048):
    f=f'C:/Users/oh12k/Desktop/IMG_{3600+i}.jpeg' if n=='dining' else cat[G.KEY.get(n,n)]['photos'][i][1]
    im=ImageOps.exif_transpose(Image.open(f)).convert('RGB');im.thumbnail((e,e))
    if n=='dining':
        b=G.BOX[(n,i)];w,h=im.size;p=40;im=im.crop([int(max(0,b[0]-p)*w/1000),int(max(0,b[1]-p)*h/1000),int(min(1000,b[2]+p)*w/1000),int(min(1000,b[3]+p)*h/1000)])
    return im
ten=lambda im:torch.from_numpy(np.asarray(im,np.float32)/255)[None]
rec=[]
def step(name,fn):
    torch.cuda.synchronize();torch.cuda.reset_peak_memory_stats();t=time.time();r=fn();torch.cuda.synchronize();s=time.time()-t;v=torch.cuda.max_memory_allocated()/1e9;rec[-1]['steps'][name]=[round(s,1),round(v,1)];print('  ',name,round(s,1),'s',round(v,1),'GB',flush=True);return r
ks=lambda m,seed,n,cfg,sch,p,q,l:nodes.common_ksampler(m,seed,max(1,round(n*ss)),cfg,'euler',sch,p,q,l)[0]
with torch.inference_mode():
    from comfy.bg_removal_model import load
    bg=load(C+'/models/background_removal/birefnet.safetensors')
    moge=NM.LoadMoGeModel.execute('moge_3_vitl_fp16.safetensors').args[0] if kind=='pixal' else None
    cv=nodes.CLIPVisionLoader().load_clip('dino_v3_L_naf_fp32.safetensors' if kind=='pixal' else 'dino_v3_vit_l.safetensors')[0]
    sv=nodes.VAELoader().load_vae('trellis_2_shape_vae_bf16.safetensors')[0];tv=nodes.VAELoader().load_vae('trellis_2_texture_vae_bf16.safetensors')[0]
    U=nodes.UNETLoader().load_unet('pixal3d_multiview_int8_convrot.safetensors' if kind=='pixal' else 'trellis_2_int8_convrot.safetensors','default')[0]
    cfgo=lambda s:CS.CFGOverride.execute(U,1.,s,1.).args[0]
    M0=MA.ModelSamplingSD3().patch(MA.RescaleCFG().patch(cfgo(.667),.7)[0],5.)[0];M1=MA.RescaleCFG().patch(cfgo(.769),.5)[0]
    for spec in argv[6:]:
        n,_,v=spec.partition(':');v=[x.split('@') for x in v.split(',')] if v else [[str(G.STRUCT[n][0])]];v=[(int(x[0]),float(x[1]) if len(x)>1 else 0.) for x in v]
        rec.append(dict(product=n,views=v,steps={}));print(n,v,flush=True);t0=time.time()
        try:
            im=[photo(n,i) for i,_ in v]
            crops=step('cutout',lambda:[NI.ImageCropToMask.execute(ten(x),bg.encode_image(ten(x)).float(),1024,1024,1.1 if kind=='pixal' else 1.,0,'#000000').args[0] for x in im])
            Image.fromarray(np.uint8(crops[0][0].float().cpu().numpy()*255)).save(f'{out}/{n}-input.png')
            if kind=='pixal':
                def cond():
                    g=NM.MoGeInference.execute(moge,crops[0],9,0.,1,True,True,3).args[0];f=NM.MoGeGeometryToFOV.execute(g,'horizontal','degrees').args[0];f=float(f[0]) if hasattr(f,'__len__') else float(f);rec[-1]['fov']=f
                    MM.unload_all_models();f=math.radians(f);c2w=T2._orbit_camera_to_world([a-v[0][1] for _,a in v],[0.]*len(v),1.1*.5/math.tan(f/2))
                    return T2._build_pixal3d_conditioning(cv,torch.cat(crops),c2w,torch.full((len(v),),f),torch.ones(1),num_views=len(v)).args
            else:cond=lambda:T2.Trellis2Conditioning.execute(cv,crops[0]).args
            p,q=step('condition',cond)
            s0=step('structure',lambda:ks(M0,56,12,7.5,'normal',p,q,T2.EmptyTrellis2LatentStructure.execute(1).args[0]))
            vox=step('structure decode',lambda:T2.VaeDecodeStructureTrellis2.execute(s0,sv,'32').args[0])
            p1,q1,l1=T2.Trellis2ShapeStage.execute(p,q,vox).args;rec[-1]['tokens512']=int(l1['samples'].shape[2])
            s1=step('shape 512',lambda:ks(M1,42,20,7.5,'normal',p1,q1,l1))
            if res>512:
                p2,q2,l2=step('upsample',lambda:T2.Trellis2UpsampleStage.execute(p1,q1,s1,sv,res).args);rec[-1]['tokensHigh']=int(l2['samples'].shape[2]);print('   tokens',rec[-1]['tokens512'],rec[-1]['tokensHigh'])
                s2=step('shape high',lambda:ks(M1,42,12,7.5,'simple',p2,q2,l2))
            else:p2,q2,s2=p1,q1,s1
            mesh,sub=step('shape decode',lambda:T2.VaeDecodeShapeTrellis.execute(s2,sv).args)
            vc=None
            if tex:
                p3,q3,l3=T2.Trellis2TextureStage.execute(p2,q2,s2).args;s3=step('texture',lambda:ks(U,43,12,1.,'normal',p3,q3,l3));vc=step('texture decode',lambda:T2.VaeDecodeTextureTrellis.execute(s3,tv,sub).args[0])
            rec[-1]['seconds']=round(time.time()-t0,1);rec[-1]['faces']=int(mesh.faces.shape[-2]);print('  TOTAL',rec[-1]['seconds'],'s faces',rec[-1]['faces'],flush=True)
            V=mesh.vertices[0].float().cpu().numpy();np.savez(f'{out}/{n}.npz',v=V,f=mesh.faces[0].cpu().numpy().astype(np.int32),**(dict(vc=vc.data.cpu().numpy(),col=vc.voxel_colors.float().cpu().numpy().astype(np.float16),r=vc.resolution) if vc is not None and vc.voxel_colors is not None else {}))
            MM.unload_all_models();MM.soft_empty_cache()
            if not os.environ.get('VIEW'):
                rec[-1]['size']=[round(float(x),3) for x in V.max(0)-V.min(0)];json.dump(rec,open(f'{out}/rec.json','w'),indent=1);continue
            if vc is not None:mesh=MP.PaintMesh.execute(mesh,vc).args[0]
            lo,hi=V.min(0),V.max(0);ce=(lo+hi)/2;R=float(np.linalg.norm(hi-lo))/2/math.tan(math.radians(15))*1.02;rec[-1]['size']=[round(float(x),3) for x in hi-lo];T=[Image.open(f'{out}/{n}-input.png').resize((400,400))]
            for mode,az,el in ((['vertex colors'] if vc is not None else ['solid'])[0],0,5),(('vertex colors' if vc is not None else 'solid'),40,20),(('vertex colors' if vc is not None else 'solid'),215,20),('solid',0,5),('solid',40,20),('solid',215,20):
                z,e=math.radians(az),math.radians(el);pos=ce+R*np.array([math.sin(z)*math.cos(e),math.sin(e),math.cos(z)*math.cos(e)])
                x=MP.RenderMesh.execute(mesh,mode,400,400,'#ffffff',None,dict(position=dict(zip('xyz',map(float,pos))),target=dict(zip('xyz',map(float,ce))),fov=30,zoom=1)).args[0][0].float().cpu().numpy();T.append(Image.fromarray(np.uint8(np.clip(x,0,1)*255)))
            sh=Image.new('RGB',(400*len(T),400),'white')
            for j,x in enumerate(T):sh.paste(x,(400*j,0))
            sh.save(f'{out}/{n}.png')
        except Exception as e:
            import traceback;traceback.print_exc();rec[-1]['error']=repr(e)[:300];rec[-1]['seconds']=round(time.time()-t0,1)
        json.dump(rec,open(f'{out}/rec.json','w'),indent=1);MM.unload_all_models();MM.soft_empty_cache()
