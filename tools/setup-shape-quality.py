"""Enable the verified, already installed serial shape comparison without replacing the baseline."""
from pathlib import Path
import os,sys,json,hashlib,shutil,time
root=Path(__file__).resolve().parents[1];sys.path.insert(0,str(root/'apps/ue/Tools'))
from shape_quality import QUALITY_HASH
checkpoint=root/'local-models/hunyuan3d-2.1/model.fp16.ckpt'
with checkpoint.open('rb') as file:assert hashlib.file_digest(file,'sha256').hexdigest()==QUALITY_HASH,'Official quality checkpoint hash mismatch'
profile_path=Path(os.environ['LOCALAPPDATA'])/'Yohaku/LocalGeneration/runtime.json'
profile=json.loads(profile_path.read_text(encoding='utf-8-sig'))
profile.update(shapeQualityMode='compare-single-view',qualityShapeCheckpoint=str(checkpoint))
if '--configure' in sys.argv:
 backup=profile_path.with_name('runtime.before-quality-'+time.strftime('%Y%m%d-%H%M%S')+'.json');shutil.copy2(profile_path,backup)
 temporary=profile_path.with_suffix('.quality.tmp');temporary.write_text(json.dumps(profile,ensure_ascii=False,indent=2),encoding='utf-8');temporary.replace(profile_path)
 print('Enabled serial verified shape comparison; baseline retained')
else:print('Verified; pass --configure to update runtime settings')
