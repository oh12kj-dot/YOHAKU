"""Speed and quality of the cut-out, depth and multi-photo camera models, run through ComfyUI's own code."""
import sys,os,json,time
W=os.path.dirname(os.path.abspath(__file__));C='C:/AI/ComfyUI_windows_portable/ComfyUI';sys.path[:0]=[C,W];argv=sys.argv;sys.argv=[argv[0]]
os.chdir(C)
import torch,numpy as np
from PIL import Image,ImageOps,ImageDraw
import truth as G
import comfy.model_management as MM,folder_paths
sys.path+=['C:/AI/App_Dev/YOHAKU/local-runtime/triposr_packages','C:/AI/App_Dev/YOHAKU/local-runtime/python_packages']
import onnxruntime as ort
cat=json.load(open(W+'/catalog.json',encoding='utf-8'))
def photo(n,i,e=1280):
    f=f'C:/Users/oh12k/Desktop/IMG_{3600+i}.jpeg' if n=='dining' else cat[G.KEY.get(n,n)]['photos'][i][1]
    im=ImageOps.exif_transpose(Image.open(f)).convert('RGB');im.thumbnail((e,e));return im
def ten(im):return torch.from_numpy(np.asarray(im,np.float32)/255)[None]
def clock(fn):
    torch.cuda.synchronize();torch.cuda.reset_peak_memory_stats();t=time.time();r=fn();torch.cuda.synchronize();return r,time.time()-t,torch.cuda.max_memory_allocated()/1e9
want=argv[1:] or ['cut','moge','da3']
with torch.inference_mode():
    if 'cut' in want:
        from comfy.bg_removal_model import load
        M,t,_=clock(lambda:load(C+'/models/background_removal/birefnet.safetensors'));print('birefnet load',round(t,1))
        base='C:/AI/App_Dev/YOHAKU/local-models/triposr/segmentation/'
        S={k:ort.InferenceSession(base+f,providers=['CPUExecutionProvider']) for k,f in (('isnet','isnet-general-use.onnx'),) if os.path.exists(base+f)}
        def isnet(im):
            a=np.asarray(im.resize((1024,1024),Image.BILINEAR),np.float32);a=a/max(a.max(),1e-6)-.5;o=S['isnet'].run(None,{S['isnet'].get_inputs()[0].name:a.transpose(2,0,1)[None].astype(np.float32)})[0][0,0];o=(o-o.min())/(np.ptp(o)+1e-9)
            return np.asarray(Image.fromarray(np.uint8(o*255)).resize(im.size,Image.BILINEAR))/255.
        def biref(im):return M.encode_image(ten(im))[0].float().cpu().numpy()
        tiles=[];rows=[]
        for (n,i),g in G.BOX.items():
            im=photo(n,i);w,h=im.size;b=np.array(g)/1000*[w,h,w,h];pad=.06*max(b[2]-b[0],b[3]-b[1]);q=[int(max(0,b[0]-pad)),int(max(0,b[1]-pad)),int(min(w,b[2]+pad)),int(min(h,b[3]+pad))]
            row=[n+str(i)];T=[im]
            for name,fn in (('isnet',isnet),('birefnet',biref)):
                m,t,v=clock(lambda:fn(im.crop(q)));full=np.zeros((h,w));full[q[1]:q[3],q[0]:q[2]]=m;k=full>.5;ys,xs=np.where(k)
                if len(xs)<50:row+=[name,0,round(t,2)];box=0
                else:
                    c=[np.percentile(xs,.5),np.percentile(ys,.5),np.percentile(xs,99.5),np.percentile(ys,99.5)];inter=max(0,min(c[2],b[2])-max(c[0],b[0]))*max(0,min(c[3],b[3])-max(c[1],b[1]));box=inter/((c[2]-c[0])*(c[3]-c[1])+(b[2]-b[0])*(b[3]-b[1])-inter);row+=[name,round(box,2),round(t,2),round(v,1)]
                a=np.asarray(im,float).copy();a[~k]=a[~k]*.2+[180,0,180];T.append(Image.fromarray(np.uint8(np.clip(a,0,255))))
            print(row,flush=True);rows.append(row);tiles.append((n+str(i),T))
        s=Image.new('RGB',(3*300*2,8*235),'white');d=ImageDraw.Draw(s)
        for k,(n,T) in enumerate(tiles):
            for j,t in enumerate(T):
                t=t.copy();t.thumbnail((296,215));s.paste(t,((k%2)*900+j*300,(k//2)*235+18))
            d.text(((k%2)*900+4,(k//2)*235+2),n+'  photo | isnet in box | BiRefNet in box',(0,0,0))
        s.save(W+'/cut.png');MM.unload_all_models();MM.soft_empty_cache()
    if 'moge' in want:
        import comfy_extras.nodes_moge as NM
        M,t,_=clock(lambda:NM.LoadMoGeModel.execute('moge_3_vitl_fp16.safetensors').args[0]);print('moge load',round(t,1))
        for n,i in [('dining',k) for k in range(5)]+[('porto',3),('sala',0),('kaino',5),('meraki',1)]:
            im=photo(n,i);g,t,v=clock(lambda:NM.MoGeInference.execute(M,ten(im),9,0.,1,True,True,3).args[0])
            f=NM.MoGeGeometryToFOV.execute(g,'horizontal','degrees').args[0];f=float(f[0]) if hasattr(f,'__len__') else float(f)
            ex=''
            if n=='dining':
                w,h=im.size;fx=26/43.267*np.hypot(w,h);ex=f'EXIF fov {2*np.degrees(np.arctan(w/2/fx)):.1f}'
            print('moge',n,i,'fov',round(f,1),ex,'sec',round(t,2),'VRAM GB',round(v,1),flush=True)
        MM.unload_all_models();MM.soft_empty_cache()
    if 'da3' in want:
        import comfy_extras.nodes_depth_anything_3 as ND
        M,t,_=clock(lambda:ND.LoadDA3Model.execute('depth_anything_3_base.safetensors','fp32').args[0]);print('da3 load',round(t,1))
        for n,idx in (('dining',[0,1,2,3,4]),('sala',[7,9,10,11,6]),('kaino',[0,1,2,3]),('porto',[0,3,6]),('demi',[0,1,2,3])):
            ims=[]
            for i in idx:
                im=photo(n,i,1024);c=Image.new('RGB',(1024,1024),(255,255,255));c.paste(im,((1024-im.width)//2,(1024-im.height)//2));ims.append(ten(c))
            try:
                g,t,v=clock(lambda:ND.DA3Inference.execute(M,torch.cat(ims),504,'upper_bound_resize',dict(mode='multiview',ref_view_strategy='saddle_balanced',pose_method='cam_dec')).args[0])
                E=g.get('extrinsics');E=E.float().cpu().numpy().reshape(-1,E.shape[-2],E.shape[-1]);K=g.get('intrinsics');K=K.float().cpu().numpy().reshape(-1,3,3)
                fw=[-(e[:3,:3].T@np.array([0,0,1.])) for e in E];rel=[round(float(np.degrees(np.arccos(np.clip(fw[0]@f,-1,1))))) for f in fw]
                print('da3',n,idx,'angle of each view direction from the first',rel,'fov',[round(float(2*np.degrees(np.arctan(g['depth'].shape[-1]/2/k[0,0]))),0) for k in K],'sec',round(t,2),'VRAM GB',round(v,1),flush=True)
            except Exception as e:print('da3',n,'error',repr(e)[:300],flush=True)
