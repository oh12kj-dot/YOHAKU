"""Bind an experimental, locally generated material to photo and execution evidence."""
from pathlib import Path
import copy,hashlib,json,shutil,urllib.parse
import numpy as np
from PIL import Image

def apply_generated(study,out,plan,scale_mm):
    study,out=Path(study),Path(out)
    read=lambda name:json.loads((study/name).read_text(encoding='utf-8'))
    source,execution,submission,history,workflow,runtime=[read(n+'.json') for n in ['source','execution','submission','history','workflow','runtime']]
    evidence=plan['analysis']['surfaceEvidence'];closeup=evidence['closeupMaterial']
    photo=next(s for s in evidence['sources'] if s['id']==closeup['sourceId'])
    if source['sha256']!=photo['sha256'] or source['roiPixels']!=closeup['roiPixels'] or source['decodedRoiSha256']!=closeup['sampleSha256'] or source['decoding']!='exif-transpose-rgb':raise ValueError('Generated material reference does not match decoded closeup')
    pid=submission['prompt_id'];host=urllib.parse.urlparse(execution['endpoint'])
    if host.hostname not in ('127.0.0.1','localhost') or host.scheme!='http' or execution['status']!='generated-needs-visual-and-3d-review' or execution['promptId']!=pid or history['prompt'][1]!=pid or history['status']['status_str']!='success' or not history['status']['completed'] or history['prompt'][2]!=workflow:raise ValueError('Generated material execution chain mismatch')
    expected={'diffusion':('1','unet_name','qwen_image_2.1_turbo_int8_convrot.safetensors'),'textEncoder':('2','clip_name','qwen3vl_8b_w4a8.safetensors'),'vae':('3','vae_name','qwen_image_2.1_vae_bf16.safetensors')}
    valid_hash=lambda value:len(value)==64 and all(c in '0123456789abcdef' for c in value)
    if not all(runtime.get(k) is True for k in ['compilerDisabled','customNodesDisabled','weightsHashedBeforeSubmission']) or set(runtime['weights'])!=set(expected):raise ValueError('Unsupported material runtime provenance')
    for role,(node,key,name) in expected.items():
        weight=runtime['weights'][role]
        if weight['file']!=name or workflow[node]['inputs'][key]!=name or not valid_hash(weight['sha256']):raise ValueError('Material model binding mismatch')
    if set(runtime['implementations'])!={'comfy_extras/nodes_qwen.py','comfy/ldm/qwen_image21/model.py','comfy/cli_args.py'} or not all(valid_hash(h) for h in runtime['implementations'].values()):raise ValueError('Missing material implementation hashes')
    raw=(study/'generated.png').read_bytes();raw_hash=hashlib.sha256(raw).hexdigest()
    if raw_hash!=execution['generatedSha256']:raise ValueError('Generated material bytes changed')
    if not np.isfinite(scale_mm) or not 10<=scale_mm<=2000:raise ValueError('Invalid estimated material span')
    grouping=evidence.get('materialGroups')
    if not grouping or grouping['result']['sameUpholstery'] is not True:raise ValueError('No explicitly shared upholstery group')
    indices=[i for i,s in enumerate(plan['samples']) if s['kind']=='fabric']
    if not indices:raise ValueError('No upholstery samples to replace')
    with Image.open(study/'generated.png') as im:
        if im.width!=im.height or im.width not in (256,512,1024):raise ValueError('Unsupported generated material dimensions')
        tile=np.asarray(im.convert('RGB'),np.float32)/255
    target=np.median([s['meanRgb'] for i,s in enumerate(plan['samples']) if i in indices],axis=0)
    adjusted=tile-np.median(tile.reshape(-1,3),axis=0)+target;clipped=float(np.mean((adjusted<0)|(adjusted>1)));tile=np.clip(adjusted,0,1)
    blend=16
    for k in range(blend):
        a=.5*(1-k/blend);left=tile[:,k].copy();right=tile[:,-1-k].copy();tile[:,k]=left*(1-a)+right*a;tile[:,-1-k]=right*(1-a)+left*a
        top=tile[k].copy();bottom=tile[-1-k].copy();tile[k]=top*(1-a)+bottom*a;tile[-1-k]=bottom*(1-a)+top*a
    tile[-1]=tile[0];tile[:,-1]=tile[:,0]
    shutil.copyfile(study/'generated.png',out/'generated-material-raw.png')
    Image.fromarray(np.uint8(np.rint(tile*255))).save(out/'generated-material-tile.png')
    for i in indices:
        shutil.copyfile(out/'generated-material-tile.png',out/f'evidence-tile-{i}.png');plan['samples'][i]['tileScaleMm']=float(scale_mm)
    record=dict(version=1,mode='local-photo-conditioned-generated-material-v1',sourceId=closeup['sourceId'],sourceSha256=photo['sha256'],roiPixels=closeup['roiPixels'],decodedRoiSha256=closeup['sampleSha256'],decoding=source['decoding'],rawSha256=raw_hash,tileSha256=hashlib.sha256((out/'generated-material-tile.png').read_bytes()).hexdigest(),dimensions=[len(tile),len(tile)],tileScaleMm=float(scale_mm),scaleStatus='estimated-not-calibrated',contentStatus='generated-approximation-not-observed-texels',affectedSampleIndices=indices,transforms=dict(colorSpace='sRGB-code-values',targetMedian=target.tolist(),edgeBlendPixels=blend,clippedFraction=clipped,implementationHash=hashlib.sha256(Path(__file__).read_bytes()).hexdigest()),execution=execution,submission=submission,history=history,workflow=workflow,runtime=runtime)
    (out/'generated-material.json').write_text(json.dumps(record,ensure_ascii=False,separators=(',',':')),encoding='utf-8')
    evidence['materialGeneration']=dict(recordSha256=hashlib.sha256((out/'generated-material.json').read_bytes()).hexdigest())
    plan['estimated'].append('AI-generated-upholstery-pattern-not-measured-product-albedo')
    return record
