"""Bounded local product-photo reconstruction. No server, shell, or paid API."""
from pathlib import Path
import json,sys,re,urllib.request,traceback,time
sys.dont_write_bytecode=True
sys.path.insert(0,str(Path(__file__).resolve().parent))
from owned_process_group import join
from reconstruction_recipe import atomic_json

class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self,*args,**kwargs):return None

job_path=Path(sys.argv[1]).resolve()
profile_path=Path(sys.argv[2]).resolve()
out=job_path.parent
started=time.perf_counter()

def status(message,state='running'):
    seconds=int(time.perf_counter()-started)
    atomic_json(out/'status.json',{'state':state,'message':message+f'（経過 {seconds//60}:{seconds%60:02d}）'})

try:
    join(sys.argv[3:])
    assert job_path.stat().st_size<=1024*1024 and profile_path.stat().st_size<=16384
    job=json.loads(job_path.read_text(encoding='utf-8-sig'))
    profile=json.loads(profile_path.read_text(encoding='utf-8-sig'))
    profile['_cacheRoot']=str(profile_path.parent/'multiview-cache')
    profile['_modelRoot']=str(out.parent.parent) if out.parent.name=='jobs' else ''
    assert profile.get('generator')=='TRELLIS.2'
    assert re.fullmatch(r'study-mv-[0-9a-f]{32}',job['assetId'])
    assert isinstance(job['seed'],int) and 0<=job['seed']<=2147483647
    source=job['source'];variant=next(v for v in source['variants'] if v['id']==job['variantId'])
    from comfy_runtime import verify_revision
    status('ComfyUIの生成環境を確認しています')
    profile['_comfyRevision'] = verify_revision(profile)
    from multiview_reconstruction import reconstruct
    reused=reconstruct(job,profile,out,status)
    atomic_json(out/'total-timing.json',dict(seconds=time.perf_counter()-started,reused=bool(reused)))
    manifest=json.loads((out/'manifest.json').read_text(encoding='utf-8'))
    status((manifest.get('warning','')+' ') + ('保存済みの同一モデルを再利用しました。' if reused else '形と色・表面を作成しました。写真との比較と寸法確認へ進めます。'),'completed')
except Exception as error:
    # Preserve the original traceback even if reporting progress also fails.
    (out/'error.txt').write_text(traceback.format_exc(),encoding='utf-8')
    try:
        status('家具の生成に失敗しました。部屋と既存の家具は保持しています。 '+str(error)[:500],'failed')
    except OSError:
        pass
    raise
