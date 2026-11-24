"""Reviewed structural recipe for one AV cabinet; not general image inference."""
from pathlib import Path
import hashlib, json, sys, time
from reconstruction_recipe import atomic_json, collision_parts

PROFILE = 'greeniche-av1200-walnut-photo-v1'
IMAGE = 'https://static2.flymee.jp/product_images/525b-105853/202009231745471422.jpg'
IMAGE_HASH = 'e0a63d86f96e4c3df33e63d56b09b989a9eee1c82408acf0d99d6b14a5f74736'

def supports(source, variant):
    return (source.get('productId') == '105853' and source.get('name') == 'greeniche original furniture AV Board 1200'
        and source.get('dimensions') == dict(widthMm=1200, depthMm=400, heightMm=450)
        and variant.get('id') == '16357' and variant.get('name') == 'ウォルナット' and variant.get('imageUrl') == IMAGE)

def geometry():
    import numpy as np
    vertices, faces, uvs, components = [], [], [], []
    def board(name, low, high, grain='horizontal'):
        start, first = len(vertices), len(faces)
        x0,y0,z0=low; x1,y1,z1=high
        # Each face has its own UV frame and vertices: hard, planar board edges.
        corners=[(x0,y0,z0),(x1,y0,z0),(x1,y1,z0),(x0,y1,z0),
                 (x0,y0,z1),(x1,y0,z1),(x1,y1,z1),(x0,y1,z1)]
        for indices in [(3,2,1,0),(4,5,6,7),(0,1,5,4),(2,3,7,6),(1,2,6,5),(3,0,4,7)]:
            offset=len(vertices);vertices.extend(corners[i] for i in indices)
            uv=[(0,1),(1,1),(1,0),(0,0)]
            if grain=='vertical':uv=[(v,u) for u,v in uv]
            uvs.extend(uv); faces.extend([(offset,offset+1,offset+2),(offset,offset+2,offset+3)])
        components.append(dict(name=name,vertices=[start,len(vertices)],faces=[first,len(faces)],low=low,high=high,grain=grain))
    # Published overall size, 150mm legs, 20mm boards and 570x365x260mm bays.
    board('top',[-600,-200,430],[600,200,450])
    board('bottom',[-600,-200,150],[600,200,170])
    for label,x in [('left-side',-600),('partition',-10),('right-side',580)]:
        board(label,[x,-200,170],[x+20,200,430])
    # 365mm clear depth; open back, as documented. No optional drawer/back panel.
    for label,x0,x1 in [('left-shelf',-580,-10),('right-shelf',10,580)]:
        board(label,[x0,-165,290],[x1,200,310])
    board('sliding-door-left',[-580,-200,171],[0,-184,429])
    # Square legs and low stretchers estimated from the reviewed front photo.
    for side,x in [('left',-360),('right',360)]:
        for end,y in [('front',-140),('rear',140)]:
            board(f'{side}-{end}-leg',[x-15,y-15,0],[x+15,y+15,150],'vertical')
        board(f'{side}-side-rail',[x-15,-125,55],[x+15,125,80])
    for end,y in [('front',-140),('rear',140)]:
        board(f'{end}-stretcher',[-345,y-15,55],[345,y+15,80])
    # UE's placement convention faces +Y; reflection also reverses winding.
    # This keeps the sliding panel on the viewer's left in the native camera.
    vertices=np.array(vertices,float);vertices[:,1]*=-1
    faces=np.array(faces,int)[:,::-1]
    for part in components:
        low,high=part['low'],part['high']
        part['low']=[low[0],-high[1],low[2]];part['high']=[high[0],-low[1],high[2]]
    return vertices,faces,np.array(uvs,float),components

def reconstruct(job, profile, out, status):
    sys.path.insert(0,profile['triposrPackages'])
    import numpy as np
    from PIL import Image
    source=job['source'];variant=next(v for v in source['variants'] if v['id']==job['variantId'])
    assert supports(source,variant) and job['assetId'].startswith('study-analytic-')
    sha=lambda name:hashlib.sha256((out/name).read_bytes()).hexdigest()
    assert sha('source-image.bin')==IMAGE_HASH, 'Reviewed photograph changed; structural recipe requires review'
    status('掲載寸法と商品写真から板・開口・角脚を分けて再構成しています')
    started=time.perf_counter();v,f,uv,components=geometry()
    crop=[85,175,295,255]
    with Image.open(out/'source-image.bin') as image:
        assert image.size==(600,450)
        patch=image.convert('RGB').crop(crop).resize((1024,1024),Image.Resampling.LANCZOS)
        patch.save(out/'base-color.png')
    Image.new('RGB',(1024,1024),(128,128,255)).save(out/'normal.png')
    Image.new('L',(1024,1024),165).save(out/'roughness.png')
    Image.new('L',(1024,1024),0).save(out/'metallic.png')
    atomic_json(out/'mesh.json',dict(version=2,units='mm-x-depth-height',vertices=v.tolist(),triangles=f.reshape(-1).tolist(),uvs=uv.tolist(),colors=np.ones(v.shape).tolist()))
    materials={role:dict(file=name,sha256=sha(name),width=1024,height=1024) for role,name in
        [('baseColor','base-color.png'),('normal','normal.png'),('roughness','roughness.png'),('metallic','metallic.png')]}
    estimated=['shelf-elevation','door-thickness-and-track','leg-section-and-setback','stretchers','grain-and-reflectance']
    atomic_json(out/'recipe.json',dict(version=1,generator='PhotoGuidedAnalytic',profile=PROFILE,
        primaryImage=dict(url=IMAGE,sha256=IMAGE_HASH,woodSamplePixels=crop),
        published=dict(overallMm=[1200,400,450],legHeightMm=150,boardThicknessMm=20,bayInteriorMm=[570,365,260],back='open'),
        estimates=estimated,components=components,front='positive-y',drawer='not-selected-not-modeled',
        reference='https://flymee.jp/product/105853/',sources={name:hashlib.sha256((Path(__file__).parent/name).read_bytes()).hexdigest()
        for name in ['avboard_reconstruction.py','analytic_reconstruction.py','reconstruction_recipe.py','local-3d-worker.py']}))
    summary='写真と掲載寸法から板・棚の開口・角脚を再構成。棚位置・扉厚・脚断面・木目は推定。背面は開放、追加引出しは未選択です。実物との照合前です。'
    atomic_json(out/'quality.json',dict(version=1,status='unadopted-study',profile=PROFILE,calibrated=False,
        dimensions=dict(status='single-source-unverified',fittedSizeMm=[1200,400,450],officialResearch=dict(status='component-review-required',summary=summary)),
        components=components,estimated=estimated,checks=dict(planarBoards=True,openBack=True,optionalDrawer=False,visualApproval='pending')))
    atomic_json(out/'manifest.json',dict(format='yohaku-generated-study',version=3,id=job['assetId'],name=source['name']+' / '+variant['name']+' / 形状改善版',
        candidateId=job['candidateId'],source=source,variantId=variant['id'],imageUrl=IMAGE,imageHash=IMAGE_HASH,meshHash=sha('mesh.json'),
        generatedAt=time.strftime('%Y-%m-%dT%H:%M:%SZ',time.gmtime()),sizeMm=[1200,400,450],dimensionStatus='single-source-unverified',
        materialStatus='generated-pbr-estimated',qualityStatus='unadopted-study',inferred=['back-and-hidden-surfaces','component-dimensions','roughness','photo-derived-grain'],
        coordinates='mm-x-depth-height-centered-floor',parts=collision_parts(v,f),settings=dict(profile=PROFILE,revision=1,textureResolution=1024),
        generator=dict(name='PhotoGuidedAnalytic',sourceRevision=PROFILE),recipeHash=sha('recipe.json'),qualityHash=sha('quality.json'),materials=materials))
    atomic_json(out/'generation-statistics.json',dict(seconds=time.perf_counter()-started,vertices=len(v),triangles=len(f),profile=PROFILE))
