"""generation-full.py OUT [product ...] : the whole worker pipeline (photo analysis to finished model) on the local test photos.
Photos come from local-models/test-photos instead of the web; everything else is the app's own code."""
from pathlib import Path
import os,sys,json,time,hashlib,shutil,uuid,traceback,importlib.util
spec=importlib.util.spec_from_file_location('study',Path(__file__).with_name('generation-study.py'));S=importlib.util.module_from_spec(spec);spec.loader.exec_module(S)
def profile(out):
    p=S.profile();g=Path(p['localModels'])/'gemma-4-12b-it-qat-q4_0'
    p.update(generator='TRELLIS.2',photoAnalysisModel=str(g/'gemma-4-12b-it-qat-q4_0.gguf'),photoAnalysisProjector=str(g/'mmproj-gemma-4-12b-it-qat-q4_0.gguf'),photoAnalysisModelRoot=str(g))
    return p
def listing_note(name):
    """The app's own reading of the product page (which part a listed height measures), as the app passes it."""
    path=Path(os.environ['LOCALAPPDATA'])/'Yohaku/ProductCandidates/candidates.yohaku.json'
    def walk(o):
        if isinstance(o,dict):
            if 'alternateConfiguration' in o and ' '.join(str(o.get('name','')).split())==' '.join(name.split()):yield o['alternateConfiguration']
            for v in o.values():yield from walk(v)
        elif isinstance(o,list):
            for v in o:yield from walk(v)
    return next(walk(json.loads(path.read_text(encoding='utf-8-sig'))),'') if path.exists() else ''
def job(key,row):
    images=[dict(id=hashlib.md5(f'{key}{i}'.encode()).hexdigest(),url=f'local://{key}/{i}',caption='') for i in range(len(row['photos']))]
    dims=row['row'].get('dims') or row['row']['dimensions'];main=S.MAIN.get(key,0)
    variant=dict(id='v',name=row['row'].get('variant') or '木製',imageUrl=images[main]['url'],images=images)
    return dict(candidateId=str(uuid.UUID(hashlib.md5(key.encode()).hexdigest())),variantId='v',assetId='study-mv-'+hashlib.md5(key.encode()).hexdigest(),seed=42,
        source=dict(productId='study-'+key,name=row['name'].replace('\r\n',' '),dimensions=dims,variants=[variant],alternateConfiguration=listing_note(row['name']),retrievedAt=''))
if __name__=='__main__':
    root=Path(sys.argv[1]).resolve();want=sys.argv[2:]
    import multiview_photos,multiview_reconstruction as MR
    P=S.products();local={f'local://{k}/{i}':f for k,r in P.items() for i,f in enumerate(r['photos'])}
    def download(url,path,product,model_root=''):
        data=local[url].read_bytes();path.write_bytes(data);return hashlib.sha256(data).hexdigest()
    multiview_photos.download=download
    summary_file=root/'summary.json'
    for key,row in P.items():
        if want and not any(w.lower() in key.lower() for w in want):continue
        out=root/key;redo=os.environ.get('SURFACE')=='1' and (out/'raw-shape.npz').exists();reshape=os.environ.get('SURFACE')=='2' and (out/'photo-selection.json').exists()
        if not redo and not reshape:shutil.rmtree(out,ignore_errors=True)
        out.mkdir(parents=True,exist_ok=True);began=time.time();marks=[]
        def status(text,state='running'):marks.append((round(time.time()-began,1),text))
        j=job(key,row);(out/'job.json').write_text(json.dumps(j,ensure_ascii=False),encoding='utf-8')
        try:
            prof=profile(out);prof.pop('_cacheRoot',None);prof.update(_cacheRoot='',_keepShape=True)
            if redo:
                # Surface stage only, on the kept shape and photo answers.
                import numpy as np
                for n in ('material-plan.json',):(out/n).unlink(missing_ok=True)
                d=np.load(out/'raw-shape.npz');m=json.loads((out/'manifest.json').read_text(encoding='utf-8'));sel=json.loads((out/'photo-selection.json').read_text(encoding='utf-8'))['photos'];inputs=m['inputs']['photos']
                cut=next((p.get('cutBox') for p in sel if p['id']==inputs[0]['id']),None);t=time.time()
                a=MR.write_surface(j,out,d['vertices'],d['faces'],inputs,sel,status,prof,(d['highVertices'],d['highFaces'],dict(points=d['fieldPoints'],values=d['fieldValues'].astype(np.float32)/255)),json.loads((out/'shape-report.json').read_text(encoding='utf-8')),cut)
                g=json.loads((out/'generation-statistics.json').read_text(encoding='utf-8'));g['appearance']=a;g['timings']['surface']=time.time()-t;(out/'generation-statistics.json').write_text(json.dumps(g),encoding='utf-8')
            elif reshape:
                # Shape and surface on the kept photo answers.
                sel=json.loads((out/'photo-selection.json').read_text(encoding='utf-8'))['photos'];first=json.loads((out/'manifest.json').read_text(encoding='utf-8'))['inputs']['photos'][0]['id']
                import hashlib as H
                plan=out/'material-plan.json';m=json.loads(plan.read_text(encoding='utf-8'));m['analysis']['materialSamplingCodeHash']=H.sha256((Path(MR.__file__).parent/'material_synthesis.py').read_bytes()).hexdigest();plan.write_text(json.dumps(m),encoding='utf-8')
                MR.generate(j,prof,out,status,sel,dict(front=next(p for p in sel if p['id']==first)))
            else:MR.reconstruct(j,prof,out,status)
            error=''
        except Exception:error=traceback.format_exc();print(error,flush=True)
        summary=json.loads(summary_file.read_text(encoding='utf-8')) if summary_file.exists() else {}
        record=dict(seconds=round(time.time()-began,1),error=error[-1500:],stages=marks)
        if not error:
            stats=json.loads((out/'generation-statistics.json').read_text(encoding='utf-8'));q=json.loads((out/'quality.json').read_text(encoding='utf-8'));a=stats['appearance']
            record.update(review=q['review'],shape=stats['shape'],timings=stats['timings'],covered=round(a['coveredTexels']/max(1,a['coveredTexels']+a['inferredTexels']),3),
                cameras=[{k:c.get(k) for k in ('id','accepted','reason','azimuthDegrees','fullMeshSilhouetteIoU','textureOnly','patternAgreement','seconds')} for c in a['cameras']])
        summary[key]=record;summary_file.write_text(json.dumps(summary,ensure_ascii=False,indent=1),encoding='utf-8')
        print(key,record['seconds'],'s',record.get('review'),record.get('covered'),[(c['accepted'],c['reason'],c['azimuthDegrees'] and round(c['azimuthDegrees']),c.get('fullMeshSilhouetteIoU') and round(c['fullMeshSilhouetteIoU'],3)) for c in record.get('cameras',[])],flush=True)
