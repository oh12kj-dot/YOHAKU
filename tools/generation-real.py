"""generation-real.py OUT JOB [JOB ...] : re-runs finished app jobs (job.json with its downloaded photos) through the current worker code.
Photos already in the job folder are used instead of downloading them again."""
from pathlib import Path
import sys,json,time,hashlib,shutil,traceback,importlib.util
spec=importlib.util.spec_from_file_location('full',Path(__file__).with_name('generation-full.py'));F=importlib.util.module_from_spec(spec);spec.loader.exec_module(F)
import multiview_photos,multiview_reconstruction as MR
root=Path(sys.argv[1]).resolve()
for source in map(Path,sys.argv[2:]):
    job=json.loads((source/'job.json').read_text(encoding='utf-8-sig'));out=root/source.name;shutil.rmtree(out,ignore_errors=True);out.mkdir(parents=True);shutil.copy(source/'job.json',out/'job.json')
    def download(url,path,product,model_root=''):
        local=source/path.name
        if not local.is_file():raise FileNotFoundError(f'not in the old job: {path.name}')
        path.write_bytes(local.read_bytes());return hashlib.sha256(local.read_bytes()).hexdigest()
    multiview_photos.download=download;began=time.time()
    def status(text,state='running'):print(f'{time.time()-began:6.1f} {text}',flush=True)
    prof=F.profile(out);prof['_cacheRoot']=''
    try:MR.reconstruct(job,prof,out,status);print('DONE',source.name,job['source']['name'],round(time.time()-began,1),json.loads((out/'quality.json').read_text(encoding='utf-8'))['review'])
    except Exception:traceback.print_exc()
