"""Serial optional 2.1 candidate; failures never discard a completed baseline."""
from pathlib import Path
import gc,hashlib,json,shutil,time,math,os,uuid,threading
from contextlib import contextmanager

QUALITY_HASH='6b519fc7242f78e9b5f47ea4d55668fe3d944a2d27332f4ca68d29a6ff603f5e'
QUALITY_REVISION='0b94677654c57bb9a6b6845cd7b704ccf551d327'
QUALITY_NAME='Hunyuan3D-2.1'

def commit_candidate(out,folder):
    """Stage complete files, replace manifest last, and restore baseline on failure."""
    out=Path(out).resolve();folder=Path(folder).resolve()
    if folder.parent!=out:raise ValueError('Candidate must remain in its private generation job')
    stage=out/('selection-stage-'+uuid.uuid4().hex);backup=out/('baseline-backup-'+uuid.uuid4().hex)
    stage.mkdir();backup.mkdir();names=[];replaced=[]
    try:
        for source in folder.iterdir():
            if not source.is_file():continue
            name=source.name;names.append(name);shutil.copyfile(source,stage/name)
            if (out/name).exists():os.link(out/name,backup/name)
        for name in sorted(names,key=lambda n:n=='manifest.json'):
            os.replace(stage/name,out/name);replaced.append(name)
    except Exception:
        for name in reversed(replaced):
            if (backup/name).exists():os.replace(backup/name,out/name)
            else:(out/name).unlink()
        raise

def candidate_metrics(appearance):
    cameras=appearance.get('cameras',[])
    if len(cameras)!=1:return None
    camera=cameras[0]
    if not camera.get('accepted'):return dict(accepted=False)
    metrics=camera.get('metrics',{});values=[camera.get('fullMeshSilhouetteIoU'),metrics.get('iou'),metrics.get('meanBoundary'),metrics.get('p95Boundary'),metrics.get('openingRetention')]
    if any(type(x) not in (int,float) or not math.isfinite(x) for x in values):return None
    full,iou,mean,p95,opening=values
    return dict(accepted=iou>=.88 and mean<=1.5 and p95<=4 and opening>=.8 and full>.84,
        fullIou=full,meanBoundary=mean,p95Boundary=p95,openingRetention=opening,fitResolution=camera.get('fitResolution'))

def choose_quality(baseline,candidate):
    a=candidate_metrics(baseline);b=candidate_metrics(candidate)
    if b is None or not b['accepted']:return False,'secondary-registration-unconfirmed'
    if a is None:return False,'baseline-metrics-not-comparable'
    if not a['accepted']:return True,'secondary-registered-baseline-unconfirmed'
    if a['fitResolution']!=b['fitResolution']:return False,'evaluation-settings-not-comparable'
    if b['fullIou']-a['fullIou']>=.01 and b['meanBoundary']<=a['meanBoundary']+.10 and b['p95Boundary']<=a['p95Boundary']+.25 and b['openingRetention']>=a['openingRetention']-.02:
        return True,'registered-shape-improves'
    return False,'baseline-retained-no-clear-improvement'

@contextmanager
def quality_deadline(backend,seconds):
    if type(seconds) not in (int,float) or not math.isfinite(seconds) or not 60<=seconds<=600:raise ValueError('追加形状の時間上限が不正です。')
    expired=threading.Event()
    def interrupt():
        expired.set();backend.interrupt_current_processing(True)
    timer=threading.Timer(seconds,interrupt);timer.daemon=True;timer.start()
    try:
        yield
    except backend.InterruptProcessingException as error:
        if not expired.is_set():raise
        raise TimeoutError('追加の形状比較が時間上限を超えたため、完成済みのモデルを保持しました。') from error
    finally:
        timer.cancel();timer.join()
        if expired.is_set():backend.interrupt_current_processing(False)

def generate_quality_shape(job,profile,out,inputs,status):
    import comfy.model_management as mm
    with quality_deadline(mm,profile.get('qualityShapeTimeoutSeconds',240)):
        return _generate_quality_shape(job,profile,out,inputs,status)

def _generate_quality_shape(job,profile,out,inputs,status):
    import numpy as np
    import torch
    from PIL import Image
    import comfy.sd,comfy.model_management as mm,nodes
    from comfy_extras.nodes_hunyuan3d import Hunyuan3Dv2Conditioning,EmptyLatentHunyuan3Dv2,VAEDecodeHunyuan3D
    from comfy_extras.nodes_model_advanced import ModelSamplingAuraFlow
    from reconstruction_recipe import atomic_json
    from multiview_reconstruction import mesh_from_volume
    checkpoint=Path(profile['qualityShapeCheckpoint'])
    with checkpoint.open('rb') as file:assert hashlib.file_digest(file,'sha256').hexdigest()==QUALITY_HASH,'追加の形状モデルのチェックサムが一致しません。'
    assert len(inputs)==1 and inputs[0]['view']=='front'
    started=time.perf_counter();timings={}
    def timed(name,fn,*args):
        before=time.perf_counter();value=fn(*args);timings[name]=time.perf_counter()-before;return value
    with Image.open(out/inputs[0]['processedFile']) as image:
        image=image.convert('RGBA');rgb=Image.new('RGB',image.size,'white');rgb.paste(image,mask=image.getchannel('A'))
    pixels=torch.from_numpy(np.asarray(rgb).copy().astype(np.float32)/255).unsqueeze(0)
    try:
        with torch.inference_mode():
            raw=torch.load(str(checkpoint),map_location='cpu',weights_only=True,mmap=True)
            assert set(raw)=={'model','vae','conditioner'},'追加モデルの構成が不正です。'
            flat={group+'.'+key:value for group,weights in raw.items() for key,value in weights.items()};del raw
            loaded=timed('load',lambda:comfy.sd.load_state_dict_guess_config(flat,output_vae=True,output_clip=False,output_clipvision=True));del flat
            model,vision,vae=loaded[0],loaded[3],loaded[2]
            assert vision is not None and vae is not None
            embed=timed('conditioning',lambda:nodes.CLIPVisionEncode().encode(vision,pixels,'center')[0])
            positive,negative=Hunyuan3Dv2Conditioning.execute(embed).result
            assert list(positive[0][0].shape)==[1,1370,1024]
            atomic_json(out/'conditioning.json',dict(version=1,inputs=[dict(id=p['id'],sha256=p['sha256'],view=p['view']) for p in inputs],embeddingShape=list(positive[0][0].shape),latentPositions=4096))
            latent=EmptyLatentHunyuan3Dv2.execute(4096,1)[0];model=ModelSamplingAuraFlow().patch_aura(model,1.)[0]
            status('別の形状候補を生成し、写真の輪郭と比較しています')
            samples=timed('sampling',lambda:nodes.KSampler().sample(model,job['seed'],30,5.,'euler','normal',positive,negative,latent)[0])
            voxel=timed('decode',lambda:VAEDecodeHunyuan3D.execute(vae,samples,8000,256)[0])
            v,f=timed('mesh',mesh_from_volume,voxel.data[0].float().cpu().numpy())
            del loaded,model,vision,vae,embed,positive,negative,samples,voxel
    finally:
        mm.unload_all_models();gc.collect();mm.soft_empty_cache()
    np.savez(out/'raw-multiview-shape.npz',vertices=v,faces=f)
    timings['totalSeconds']=time.perf_counter()-started;atomic_json(out/'shape-timings.json',timings)
    return v,f,timings

def compare_shapes(job,profile,out,inputs,photos,baseline,status):
    from reconstruction_recipe import atomic_json
    from multiview_reconstruction import write_surface
    policy=profile.get('shapeQualityMode','baseline')
    if policy not in ('baseline','compare-single-view'):raise ValueError('形状品質設定が不正です。')
    if policy!='compare-single-view' or len(inputs)!=1:return baseline
    original_appearance=baseline;chosen_folder=None;selected_appearance=None
    record=dict(policy=policy,baseline=dict(generator='Hunyuan3D-2mv',status='completed',metrics=candidate_metrics(baseline)),secondary=dict(generator=QUALITY_NAME,status='not-attempted'),chosen='Hunyuan3D-2mv',reason='secondary-unavailable')
    if profile.get('qualityShapeCheckpoint') and Path(profile['qualityShapeCheckpoint']).is_file():
        try:
            folder=out/'quality-candidate';folder.mkdir(exist_ok=False)
            for name in ['source-image.bin','photo-analysis-execution.json']+[p[k] for p in inputs for k in ('file','processedFile')]:shutil.copyfile(out/name,folder/name)
            if (out/'material-plan.json').exists():shutil.copyfile(out/'material-plan.json',folder/'material-plan.json')
            if (out/'material-plan.json').exists():shutil.copyfile(out/'material-plan.json',folder/'material-plan.json')
            status('配置できる形状を確保しました。別の形状候補を比較しています')
            v,f,timing=generate_quality_shape(job,profile,folder,inputs,status)
            appearance=write_surface(job,folder,v,f,inputs,photos,True,status,profile,QUALITY_NAME)
            selected,reason=choose_quality(baseline,appearance)
            record.update(reason=reason);record['secondary'].update(status='completed',metrics=candidate_metrics(appearance),timings=timing)
            if selected:
                chosen_folder=folder;selected_appearance=appearance;record['chosen']=QUALITY_NAME
        except Exception as error:
            record.update(reason='secondary-failed-baseline-retained');record['secondary'].update(status='failed',reason=str(error)[:500])
    try:
        # Reporting belongs to the same transaction as the chosen model files.
        # Never rewrite the completed baseline recipe before its new manifest exists.
        if chosen_folder is None:
            chosen_folder=out/('selection-metadata-'+uuid.uuid4().hex);chosen_folder.mkdir()
            for name in ('recipe.json','manifest.json'):shutil.copyfile(out/name,chosen_folder/name)
        recipe=json.loads((chosen_folder/'recipe.json').read_text(encoding='utf-8'));recipe['shapeSelection']=record;atomic_json(chosen_folder/'recipe.json',recipe)
        manifest=json.loads((chosen_folder/'manifest.json').read_text(encoding='utf-8'));manifest['recipeHash']=hashlib.sha256((chosen_folder/'recipe.json').read_bytes()).hexdigest();atomic_json(chosen_folder/'manifest.json',manifest)
        commit_candidate(out,chosen_folder)
        if selected_appearance is not None:baseline=selected_appearance
    except Exception as error:
        baseline=original_appearance;record.update(chosen='Hunyuan3D-2mv',reason='selection-report-failed-baseline-retained',reportError=str(error)[:500])
    try:atomic_json(out/'shape-selection.json',record)
    except OSError:pass # Diagnostics must not invalidate a complete model.
    return baseline
