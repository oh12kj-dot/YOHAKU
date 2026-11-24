"""PORTO SMALL photo-guided reconstruction v1. Component dimensions are estimates."""
from pathlib import Path
import hashlib,json,math,time,sys
from reconstruction_recipe import atomic_json,collision_parts

PROFILE='porto-small-photo-v1'
PARAMETERS={'topThicknessMm':30,'topBevelMm':1.5,'cylinderDiameterMm':220,
            'cylinderCenterXmm':-225,'panelThicknessMm':25,'panelCenterXmm':472.5,
            'panelWidthMm':710,'supportBevelMm':1.0}
REFERENCES=[
 'https://static2.flymee.jp/product_images/304b-118522/202411071746288731.jpg',
 'https://static2.flymee.jp/product_images/304b-118522/202411071746281098.jpg',
 'https://static2.flymee.jp/product_images/304b-118522/202411071746407273.jpg',
 'https://static2.flymee.jp/product_images/304b-118522/202411071746399707.jpg']

def supports(source,variant):
    return (source.get('productId')=='118522' and source.get('name')=='JOURNAL STANDARD FURNITURE PORTO DINING TABLE SMALL'
      and source.get('dimensions')=={'widthMm':1000,'depthMm':750,'heightMm':720}
      and (variant.get('id'),variant.get('name')) in [('23834','ナチュラル'),('23835','ブラウン')]
      and variant.get('imageUrl')==REFERENCES[0 if variant.get('id')=='23834' else 1])

def geometry():
    import numpy as np
    vertices=[];faces=[];uv=[];components=[]
    def prism(outline,z0,z1,bevel,label,kind):
        start=len(vertices);face_start=len(faces)
        points=np.array(outline,float);center=points.mean(axis=0);n=len(points)
        inset=(points-center)*(1-bevel/np.max(np.linalg.norm(points-center,axis=1)))+center
        rings=[(inset,z0),(points,z0+bevel),(points,z1-bevel),(inset,z1)]
        for ring,z in rings:
            for i,(x,y) in enumerate(ring):
                vertices.append([x,y,z])
                if kind=='top':uv.append([(y+375)/750,(x+500)/1000])
                elif kind=='cylinder':uv.append([i/(n-1),z/690])
                else:uv.append([(y+375)/750,z/690])
        for r in range(3):
            for i in range(n):
                a=start+r*n+i;b=start+r*n+(i+1)%n;c=b+n;d=a+n
                faces.extend([[a,b,c],[a,c,d]])
        for r,z,reverse in [(0,z0,True),(3,z1,False)]:
            index=len(vertices);vertices.append([*center,z]);uv.append([(center[1]+375)/750,(center[0]+500)/1000] if kind=='top' else [.5,.5])
            for i in range(n):
                tri=[index,start+r*n+i,start+r*n+(i+1)%n]
                faces.append(tri[::-1] if reverse else tri)
        components.append({'name':label,'vertices':[start,len(vertices)],'faces':[face_start,len(faces)]})
    # Counterclockwise footprint: straight end at +X, semicircle at -X.
    outline=[(500,-375),(500,375),(-125,375)]
    outline.extend([(-125+375*math.cos(t),375*math.sin(t)) for t in np.linspace(math.pi/2,3*math.pi/2,97)[1:]])
    underside=720-PARAMETERS['topThicknessMm']
    prism(outline,underside,720,PARAMETERS['topBevelMm'],'top','top')
    radius=PARAMETERS['cylinderDiameterMm']/2
    circle=[(PARAMETERS['cylinderCenterXmm']+radius*math.cos(t),radius*math.sin(t)) for t in np.linspace(0,2*math.pi,128,endpoint=False)]
    prism(circle,0,underside,PARAMETERS['supportBevelMm'],'cylinder','cylinder')
    left=PARAMETERS['panelCenterXmm']-PARAMETERS['panelThicknessMm']/2
    right=PARAMETERS['panelCenterXmm']+PARAMETERS['panelThicknessMm']/2
    half=PARAMETERS['panelWidthMm']/2
    prism([(left,-half),(right,-half),(right,half),(left,half)],0,underside,PARAMETERS['supportBevelMm'],'panel','panel')
    return np.array(vertices),np.array(faces),np.clip(uv,0,1),components

def reconstruct(job,profile,out,status):
    # All heavy dependencies use the same pinned local Python environment as TripoSR.
    sys.path.insert(0,profile['triposrPackages'])
    import numpy as np
    from PIL import Image
    from scipy.ndimage import gaussian_filter
    source=job['source'];variant=next(v for v in source['variants'] if v['id']==job['variantId'])
    assert supports(source,variant) and job['assetId'].startswith('study-analytic-')
    status('商品写真と掲載寸法から天板・円柱脚・板脚を再構成しています')
    started=time.perf_counter();v,f,uv,components=geometry()
    # Clean panel patch in both exact-color studio photos (1200x900).
    sample=[650,340,820,570]
    with Image.open(out/'source-image.bin') as image:
        assert image.size==(1200,900), 'reference photograph changed; recipe needs review'
        patch=np.asarray(image.convert('RGB').crop(sample),np.float32)/255
    base=np.median(patch,axis=(0,1));broad=gaussian_filter(patch,(25,25,0))
    grain=np.clip(patch-broad,-.10,.10)
    pixels=np.clip(base+grain,.01,.98)
    texture=np.asarray(Image.fromarray(np.uint8(pixels*255)).resize((1024,1024),Image.Resampling.LANCZOS))
    Image.fromarray(texture).save(out/'base-color.png')
    Image.new('RGB',(1024,1024),(128,128,255)).save(out/'normal.png')
    Image.new('L',(1024,1024),153).save(out/'roughness.png')
    Image.new('L',(1024,1024),0).save(out/'metallic.png')
    atomic_json(out/'mesh.json',{'version':2,'units':'mm-x-depth-height','vertices':v.round(4).tolist(),
      'triangles':f.reshape(-1).tolist(),'uvs':np.array(uv).round(7).tolist(),'colors':np.ones(v.shape).tolist()})
    sha=lambda file:hashlib.sha256((out/file).read_bytes()).hexdigest()
    materials={role:{'file':file,'sha256':sha(file),'width':1024,'height':1024} for role,file in
      [('baseColor','base-color.png'),('normal','normal.png'),('roughness','roughness.png'),('metallic','metallic.png')]}
    recipe={'version':1,'generator':'PhotoGuidedAnalytic','profile':PROFILE,'parameters':PARAMETERS,
      'parameterStatus':'photo-estimated-not-measured','primaryImage':{'url':variant['imageUrl'],'sha256':sha('source-image.bin'),
      'woodSamplePixels':sample},'inspectedReferences':[{'url': 'https://static2.flymee.jp/product_images/304b-118522/202411071746288731.jpg', 'sha256': 'bcdf9138a16e249b75f8a9cbf0cffea0b55bea2db8c639ee438698369ec7a304'}, {'url': 'https://static2.flymee.jp/product_images/304b-118522/202411071746281098.jpg', 'sha256': '3673eb43aeefe17ace9ad0f05cb47bacb66b480302af19844db1957959126548'}, {'url': 'https://static2.flymee.jp/product_images/304b-118522/202411071746399707.jpg', 'sha256': 'dfec76c5010e85b531879e962517aade9bdc9c6eb4c69a5af0c66c7b2ffb8107'}, {'url': 'https://static2.flymee.jp/product_images/304b-118522/202411071746407273.jpg', 'sha256': '888847b73cb11fecfacdf1af356f70c6db1609120b21b315cd9afc9354e0a3cc'}, {'url': 'https://static2.flymee.jp/product_images/304b-118522/20241108144716266.jpg', 'sha256': '8eeb6b29c2565e921d2cded2caf69fab8ac9507594b4ca38574cae59e2cf0dca'}, {'url': 'https://static2.flymee.jp/product_images/304b-118522/202411081447339832.jpg', 'sha256': '8d7a8d0ed6aaae12670607cbe9d0bc24811a1b514223c831721108683f182d27'}],'officialDimensionReference':'https://baycrews.jp/feature/detail/17854',
      'material':'photo-sampled-oak-color-illumination-normalized-estimated-urethane',
      'sources':{name:hashlib.sha256((Path(__file__).parent/name).read_bytes()).hexdigest() for name in
      ['porto_reconstruction.py','reconstruction_recipe.py','local-3d-worker.py']}}
    atomic_json(out/'recipe.json',recipe)
    summary='商品写真と掲載寸法を基に再構成。天板厚・脚寸法・木目・反射は推定です。実物との照合前です。'
    quality={'version':1,'status':'unadopted-study','profile':PROFILE,'calibrated':False,
      'dimensions':{'status':'single-source-unverified','fittedSizeMm':[1000,750,720],
      'officialResearch':{'status':'component-review-required','summary':summary}},
      'components':components,'parameters':PARAMETERS,'checks':{'planarTop':True,'closedComponents':True,
      'componentDimensionsMeasured':False,'materialMeasured':False,'visualApproval':'pending'}}
    atomic_json(out/'quality.json',quality)
    parts=collision_parts(v,f)
    manifest={'format':'yohaku-generated-study','version':3,'id':job['assetId'],'name':source['name']+' / '+variant['name']+' / 形状改善版',
      'candidateId':job['candidateId'],'source':source,'variantId':variant['id'],'imageUrl':variant['imageUrl'],
      'imageHash':sha('source-image.bin'),'meshHash':sha('mesh.json'),'generatedAt':time.strftime('%Y-%m-%dT%H:%M:%SZ',time.gmtime()),
      'sizeMm':[1000,750,720],'dimensionStatus':'single-source-unverified','materialStatus':'generated-pbr-estimated',
      'qualityStatus':'unadopted-study','inferred':['back-and-hidden-surfaces','component-dimensions','roughness','photo-derived-grain'],
      'coordinates':'mm-x-depth-height-centered-floor','parts':parts,'settings':{'profile':PROFILE,'revision':1,'textureResolution':1024},
      'generator':{'name':'PhotoGuidedAnalytic','sourceRevision':PROFILE},'recipeHash':sha('recipe.json'),
      'qualityHash':sha('quality.json'),'materials':materials}
    atomic_json(out/'manifest.json',manifest)
    atomic_json(out/'generation-statistics.json',{'seconds':time.perf_counter()-started,'vertices':len(v),'triangles':len(f),'profile':PROFILE})
