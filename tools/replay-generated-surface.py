"""Replay the current finishing stage from retained inference, without a model rerun."""
from pathlib import Path
import sys,json,hashlib,shutil,uuid
root=Path(__file__).resolve().parents[1];sys.path.insert(0,str(root/'apps/ue/Tools'))
if __name__=='__main__':
 source,target,profile_path=map(Path,sys.argv[1:4])
 assert not target.exists(),'Replay destination must be new'
 profile=json.loads(profile_path.read_text(encoding='utf-8'))
 for key in ('triposrPackages','simplificationPackages'):sys.path.insert(0,profile[key])
 import numpy as np
 from multiview_reconstruction import write_surface
 shutil.copytree(source,target)
 job=json.loads((target/'job.json').read_text(encoding='utf-8-sig'))
 job['assetId']='study-mv-'+uuid.uuid4().hex
 (target/'job.json').write_text(json.dumps(job,ensure_ascii=False),encoding='utf-8')
 generator=json.loads((source/'manifest.json').read_text(encoding='utf-8'))['generator']['name']
 photos=json.loads((target/'photo-selection.json').read_text(encoding='utf-8'))['photos']
 conditioning=json.loads((target/'conditioning.json').read_text(encoding='utf-8'))
 inputs=[]
 for item in conditioning['inputs']:
  row=next(p for p in photos if p['id']==item['id'])
  prepared='prepared-'+row['id']+'.png'
  inputs.append(dict(id=row['id'],url=row['url'],caption=row['caption'],view=item['view'],file=row['file'],sha256=row['sha256'],processedFile=prepared,
   processedSha256=hashlib.sha256((target/prepared).read_bytes()).hexdigest(),assessment=row['assessment']))
 raw=np.load(target/'raw-multiview-shape.npz')
 write_surface(job,target,raw['vertices'],raw['faces'],inputs,photos,len(inputs)==1,print,profile,generator)
 print(json.dumps(json.loads((target/'manifest.json').read_text(encoding='utf-8'))['sizeMm']))
