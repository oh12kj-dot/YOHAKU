from pathlib import Path
import json,sys,time,traceback
sys.dont_write_bytecode=True
sys.path.insert(0,str(Path(__file__).resolve().parent))
from reconstruction_recipe import atomic_json
from local_text_geometry import generate
from owned_process_group import join

job_path=Path(sys.argv[1]);profile_path=Path(sys.argv[2]);out=job_path.parent;started=time.monotonic()
def status(message,state='running'):
    atomic_json(out/'status.json',dict(state=state,message=message+f'（{int(time.monotonic()-started)}秒）'))
try:
    join(sys.argv[3:])
    assert job_path.stat().st_size<16384 and profile_path.stat().st_size<16384
    result=generate(json.loads(job_path.read_text(encoding='utf-8-sig'))['prompt'],
                    json.loads(profile_path.read_text(encoding='utf-8-sig')),out,status)
    atomic_json(out/'recipe.json',result)
    status('文章から家具の概形を作成しました。推定寸法を確認して配置してください。','completed')
except Exception as e:
    (out/'error.txt').write_text(traceback.format_exc(),encoding='utf-8')
    status('生成に失敗しました。'+str(e)[:350],'failed')
    raise
