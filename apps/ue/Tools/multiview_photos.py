"""Bounded gallery collection and local visual assessment of real product photographs."""
from pathlib import Path
import hashlib,json,re,urllib.request,time
import math
from concurrent.futures import ThreadPoolExecutor

ASSOCIATION_PROMPT=('Compare the REFERENCE PHOTO with the CANDIDATE PHOTO. '
    'Return ONLY JSON: {"same_product":true/false,"same_finish":true/false,"same_configuration":true/false,"confidence":0.0}. '
    'Different upholstery or wood color means same_finish=false. Different size or an attached extra furniture piece means same_configuration=false. '
    'The same furniture photographed from behind or from a narrow side is still the same product and configuration. '
    'Opening its existing doors or drawers does NOT change its configuration. A rear panel can have a simpler finish than the front; compare the visible frame and legs. '
    'Do not assume that gallery images all match.')
DIRECTION_PROMPT=('Identify the viewing direction of the CANDIDATE PHOTO. If a REFERENCE PHOTO is supplied, compare the cabinet construction with it to distinguish front, rear and narrow end. '
    'Return ONLY JSON: {"whole_object":true/false,"view":"front/left/back/right/unknown","confidence":0.0}. '
    'A sofa showing its seat cushions is front; a plain rear upholstered panel without seat cushions is back; a profile showing chiefly one arm is left or right. '
    'For a cabinet, doors, drawer fronts, handles and functional openings define the FRONT, even with doors open. '
    'A broad closed continuous rear backing without those front doors/drawer divisions is BACK, not front merely because it faces the camera. '
    'A narrow end panel with the long front receding out of view is LEFT or RIGHT, not a different configuration. '
    'A three-quarter photo showing the functional front and an end is front; a three-quarter rear photo is back. '
    'A close-up, cropped furniture part, swatch or drawing is NOT a whole object. '
    'Occlusion by tables, decorations or another furniture piece means whole_object=false.')

VIEWS=('front','left','back','right')
SINGLE_MODE='single-view-fallback'
SINGLE_WARNING='1方向の正面写真から生成。背面・側面の形状と材質は推定です。'
CABINET_FEATURE_PROMPT='Look at this cabinet. Are drawer fronts or cupboard doors visible, or is this a single solid rear backing panel? Return visual observations only.'

def cabinet_panel_view(source,reference_features,features,foreground):
    """Corroborate a plain cabinet panel against physical front/end proportions.

    A narrow end has no handedness evidence; never turn it into an invented left/right input.
    """
    if not re.search(r'board|cabinet|chest|ボード|キャビネット|チェスト|箪笥',source['name'],re.I):return None
    if not reference_features or not (reference_features.get('drawer_fronts') or reference_features.get('cupboard_doors')) or reference_features.get('solid_back_panel'):return None
    if not features or features.get('drawer_fronts') or features.get('cupboard_doors') or not features.get('solid_back_panel'):return None
    bounds=foreground.get('bounds',[])
    if len(bounds)!=4 or foreground.get('cutEdges',4)!=0:return None
    width=source['dimensions']['widthMm'];depth=source['dimensions']['depthMm'];height=source['dimensions']['heightMm']
    if width/depth<1.4:return None
    aspect=(bounds[2]-bounds[0]+1)/(bounds[3]-bounds[1]+1)
    front_error=abs(math.log(aspect/(width/height)));end_error=abs(math.log(aspect/(depth/height)))
    if front_error<math.log(1.25) and end_error-front_error>.35:return 'back'
    if end_error<math.log(1.25) and front_error-end_error>.35:return 'unknown'
    return None
SIDE_BASIS='studio-silhouette-depth-proportion-and-finish-color'
SIDE_REASON='studio-side-profile-recorded-not-2mv-input'
STUDIO_BACKGROUND_DEVIATION=12.0
SIDE_PROPORTION_TOLERANCE=.12
PROPORTION_SEPARATION=.25

def srgb_to_lab(rgb):
    """sRGB (0..1, N x 3) to CIELAB, D65 white."""
    import numpy as np
    c=np.where(rgb<=.04045,rgb/12.92,((rgb+.055)/1.055)**2.4)
    xyz=c@np.array([[.4124564,.2126729,.0193339],[.3575761,.7151522,.1191920],[.1804375,.0721750,.9503041]])
    xyz/=np.array([.95047,1.,1.08883])
    f=np.where(xyz>(6/29)**3,np.cbrt(xyz),xyz/(3*(6/29)**2)+4/29)
    return np.column_stack([116*f[:,1]-16,500*(f[:,0]-f[:,1]),200*(f[:,1]-f[:,2])])

def silhouette_measures(mask,rgb):
    """Deterministic foreground cues: framing aspect, left/right mirror overlap and background plainness."""
    import numpy as np
    ys,xs=np.where(mask);crop=mask[ys.min():ys.max()+1,xs.min():xs.max()+1]
    mirror=float((crop&crop[:,::-1]).sum()/max(1,(crop|crop[:,::-1]).sum()))
    background=np.asarray(rgb,np.float32)[~mask]
    deviation=float(np.median(np.abs(background-np.median(background,0)).sum(1))) if len(background)>=100 else 1e9
    from scipy.ndimage import binary_erosion
    inner=binary_erosion(mask,iterations=4)
    if inner.sum()<100:inner=mask
    lab=np.median(srgb_to_lab(np.asarray(rgb,np.float64)[inner]/255.),0)
    return dict(aspect=float((xs.max()-xs.min()+1)/(ys.max()-ys.min()+1)),mirrorIoU=mirror,backgroundDeviation=deviation,medianLab=[float(x) for x in lab])

FINISH_DELTA_E=20.0
FINISH_CHROMA_DELTA=10.0
def finish_color_match(reference,review):
    """Independent finish guard: median foreground CIELAB of the candidate against the selected main photo."""
    import math
    a,b=(reference or {}).get('medianLab'),(review or {}).get('medianLab')
    if not a or not b:return False
    total=math.dist(a,b);chroma=math.dist(a[1:],b[1:])
    return total<=FINISH_DELTA_E and chroma<=FINISH_CHROMA_DELTA

def studio_proportion(source,review):
    """'side' when an uncut studio silhouette matches listed depth/height and clearly not width/height; 'broad' for the converse.

    Only meaningful when width and depth differ enough to separate the two proportions.
    """
    import math
    if not review or review.get('cutEdges',4)!=0 or 'aspect' not in review:return None
    if review.get('backgroundDeviation',1e9)>STUDIO_BACKGROUND_DEVIATION:return None
    d=source['dimensions'];aspect=review['aspect']
    if not aspect>0:return None
    broad=abs(math.log(aspect/(d['widthMm']/d['heightMm'])));narrow=abs(math.log(aspect/(d['depthMm']/d['heightMm'])))
    if narrow<=SIDE_PROPORTION_TOLERANCE and broad-narrow>=PROPORTION_SEPARATION:return 'side'
    if broad<=SIDE_PROPORTION_TOLERANCE and narrow-broad>=PROPORTION_SEPARATION:return 'broad'
    return None

VIEW_PROPORTION_REASON='view-label-disagrees-with-listed-proportions'
VIEW_PROPORTION_LIMIT=.5
def view_proportion_mismatch(source,row):
    """True when the outline aspect cannot be the labelled view of an object with the listed size
    (|log| difference above 0.5, i.e. a factor 1.65; a slightly oblique front stays well inside)."""
    import math
    view=row.get('assessment',{}).get('view');review=row.get('foregroundReview') or {}
    aspect=review.get('aspect');d=source.get('dimensions') or {}
    if view not in VIEWS or not aspect or review.get('cutEdges') or not all(d.get(k) for k in ('widthMm','depthMm','heightMm')):return False
    reference=(d['widthMm'] if view in ('front','back') else d['depthMm'])/d['heightMm']
    return abs(math.log(aspect/reference))>VIEW_PROPORTION_LIMIT

def side_candidate(source,row,reference_review):
    """A studio side profile the VLM rejected or mislabeled, with the selected finish confirmed visually and by colour."""
    if row.get('reason') not in ('','visual-association-or-view-unresolved','end-view-handedness-unresolved'):return False
    if caption_view(row.get('caption','')):return False
    assessment=row.get('assessment') or {}
    if assessment.get('same_finish') is not True:return False
    if not finish_color_match(reference_review,row.get('foregroundReview')):return False
    return studio_proportion(source,row.get('foregroundReview'))=='side'

CABINET_NAME=r'board|cabinet|chest|ボード|キャビネット|チェスト|箪笥'
def studio_front_candidates(source,photos,primary,reference_review):
    """Plain-background uncut fronts of the selected finish, when the main photo itself is staged."""
    if not reference_review or reference_review.get('backgroundDeviation',0)<=STUDIO_BACKGROUND_DEVIATION:return []
    rows=[]
    for row in photos:
        review=row.get('foregroundReview') or {};assessment=row.get('assessment') or {}
        if row.get('sha256')==primary['sha256'] or not row.get('eligible') or assessment.get('view')!='front':continue
        if review.get('cutEdges',4)!=0 or review.get('backgroundDeviation',1e9)>STUDIO_BACKGROUND_DEVIATION:continue
        if not finish_color_match(reference_review,review) or studio_proportion(source,review)=='side':continue
        rows.append(row)
    # Straight-on fronts first: listed width/height proportion, then left-right silhouette symmetry.
    return sorted(rows,key=lambda r:(studio_proportion(source,r['foregroundReview'])=='broad',r['foregroundReview'].get('mirrorIoU',0)),reverse=True)

def analysis_device(cuda_available,total_vram):
    # Keep the editor's resident render resources out of WDDM GPU paging.
    return 'cuda' if cuda_available and total_vram>=12*1024**3 else 'cpu'
class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self,*args,**kwargs): return None

UNICO_PRODUCT=re.compile(r'unico-[a-z0-9-]{1,100}')
UNICO_PHOTO=re.compile(r'https://www\.unico-fan\.co\.jp/cdn/shop/files/[A-Za-z0-9_.%-]+(\?v=[0-9]+)?')

def safe_photo(url,product):
    if not isinstance(url,str) or len(url)>2048 or '..' in url:return False
    # unico (read from the page in the in-app browser): photos on the store's own file CDN.
    if UNICO_PRODUCT.fullmatch(str(product)):return bool(UNICO_PHOTO.fullmatch(url))
    return bool(re.fullmatch(r'https://static2\.flymee\.jp/product_images/[A-Za-z0-9_./-]+',url)) and f'-{product}/' in url

OWNED_PHOTO=re.compile(r'yohaku-own://([0-9a-f]{32})/([0-9a-f]{32}\.(?:jpg|png|webp))')

def owned_photo(url,product,model_root):
    """The user's own furniture: a photo the app copied into <model root>/own-photos/<id>/. Never a web fetch."""
    match=OWNED_PHOTO.fullmatch(url) if isinstance(url,str) and len(url)<=256 else None
    assert match and product==f'own-{match[1]}' and model_root,'Unexpected owned photograph URL'
    folder=(Path(model_root)/'own-photos'/match[1]).resolve()
    path=(folder/match[2]).resolve()
    assert path.parent==folder and path.is_file(),'登録した写真が見つかりません。もう一度登録してください。'
    return path

def download(url,path,product,model_root=''):
    if str(product).startswith('own-'):
        data=owned_photo(url,product,model_root).read_bytes()[:16*1024*1024+1]
    else:
        assert safe_photo(url,product),'Unexpected product photograph URL'
        with urllib.request.build_opener(NoRedirect).open(url,timeout=30) as response:
            assert response.status==200 and response.headers.get_content_type() in ['image/jpeg','image/png','image/webp']
            data=response.read(16*1024*1024+1)
    assert 0<len(data)<=16*1024*1024
    path.write_bytes(data)
    return hashlib.sha256(data).hexdigest()

def caption_rejection(caption,variant,variants):
    if any(word in caption for word in ['旧仕様','取扱いを終了','取扱い終了','サイズ違い','別サイズ','引出し','引き出し','生地','寸法図','脚を取り外','別売り','オットマン','カウチ']):return 'old-or-other-configuration-or-detail'
    for other in variants:
        if other['id']!=variant['id'] and other['name']!=variant['name'] and any(f'{p}：{other["name"]}' in caption for p in ['ウッド','カラー','張地']):return 'different-variant-caption'
    return ''

def caption_view(caption):
    # The page's explicit view label is stronger evidence than an estimated VLM view.
    for label,view in [('背面|後面|後ろ姿','back'),('正面|前面全体','front'),('左側面','left'),('右側面','right')]:
        if re.fullmatch(r'(?:'+label+r')(?:イメージ|画像|写真)?[。.]?',caption.strip()):return view
    return None

def configuration_rejection(reference_caption,candidate_caption):
    def fields(text):return dict(re.findall(r'([^：、]+)：([^、]+)',text))
    reference=fields(reference_caption);candidate=fields(candidate_caption)
    return 'different-configuration-caption' if any(k in candidate and candidate[k]!=v for k,v in reference.items()) else ''

def choose_photos(photos,selected_url):
    # A verified studio front replaces a staged main photo as the shape input (ADR-029);
    # otherwise the selected main photo wins its view, then the higher confidence.
    rank=lambda r:(r['assessment'].get('shapeFront') is True,r['url']==selected_url,r['assessment']['confidence'])
    chosen={}
    for row in photos:
        if row['eligible']:
            view=row['assessment']['view']
            if view not in chosen or rank(row)>rank(chosen[view]):chosen[view]=row
    assert 'front' in chosen,'同じ商品・色・仕様の正面全体写真を確定できませんでした。別商品や接写は代用しません。'
    assert len({p['sha256'] for p in chosen.values()})==len(chosen),'異なる方向に同一の写真が選ばれました。'
    return chosen

def collect(job,profile,out,status):
    began=time.perf_counter();timings=dict(asks=[])
    from PIL import Image,ImageOps
    from quantized_photo import Analyzer,ASSOCIATION_SCHEMA,DIRECTION_SCHEMA,schema
    feature_schema=schema({k:dict(type='boolean') for k in ['drawer_fronts','cupboard_doors','solid_back_panel']})
    assert profile.get('photoAnalysisBackend')=='llama.cpp','量子化写真解析モデルの設定が必要です。'
    source=job['source'];variant=next(v for v in source['variants'] if v['id']==job['variantId'])
    gallery=variant.get('images',[])
    assert 1<=len(gallery)<=128,'写真の情報がありません。商品を読み込み直してください。'
    selected_url=variant['imageUrl']; assert any(p['url']==selected_url for p in gallery)
    reference_caption=next(p['caption'] for p in gallery if p['url']==selected_url)
    status('登録した写真の撮影方向を確認しています' if str(source.get('productId','')).startswith('own-') else '商品ページの複数写真を取得し、同じ色・仕様と撮影方向を確認しています')
    photos=[];seen=set();total=0
    workers=profile.get('photoAnalysisParallel',2)
    def fetch(entry):
        assert set(entry)=={'id','url','caption'} and re.fullmatch('[0-9a-f]{32}',entry['id'])
        reason=caption_rejection(entry['caption'],variant,source['variants']) or configuration_rejection(reference_caption,entry['caption'])
        row=dict(entry,eligible=False,reason=reason)
        if not reason:
            file='input-'+entry['id']+'.bin';path=out/file
            digest=download(entry['url'],path,source['productId'],profile.get('_modelRoot',''))
            with Image.open(path) as image:
                assert 16<=image.width<=8192 and 16<=image.height<=8192 and image.width*image.height<=16000000
            row.update(file=file,sha256=digest)
        return row
    with ThreadPoolExecutor(max_workers=workers) as pool:
        # Bound outstanding downloads as well as total retained image bytes.
        for offset in range(0,len(gallery),workers):
            for row in pool.map(fetch,gallery[offset:offset+workers]):
                if row.get('file'):
                    total+=(out/row['file']).stat().st_size
                    assert total<=128*1024*1024,'Gallery exceeds bounded image budget'
                    if row['sha256'] in seen:row['reason']='duplicate-photo'
                    seen.add(row['sha256'])
                photos.append(row)
    primary=next((p for p in photos if p['url']==selected_url and p.get('file')),None)
    assert primary is not None,'選択した仕様の主写真を使用できません。旧仕様・別仕様・接写の写真は代用しません。'
    (out/'source-image.bin').write_bytes((out/primary['file']).read_bytes())
    # A close-up can look like matching furniture to a VLM. Independently reject
    # foregrounds cut by multiple image borders before visual association.
    import sys,os
    sys.path.insert(0,profile['triposrPackages'])
    sys.path.insert(0,profile['simplificationPackages'])
    import numpy as np,rembg
    os.environ['U2NET_HOME']=profile['segmentationModelRoot']
    from multiview_cache import context,load_analysis
    if profile.get('_cacheRoot'):
        keys=context(job,profile,photos);profile['_cacheKeys']=keys
        cached=load_analysis(profile['_cacheRoot'],keys['analysis'],photos)
        if cached:
            status('写真の内容が同じため、確認済みの色・仕様・方向の判定を再利用しています')
            (out/'photo-selection.json').write_text(json.dumps(dict(version=1,photos=cached),ensure_ascii=False),encoding='utf-8')
            from quantized_photo import identity
            evidence=identity(profile);evidence.update(device='cache',dtype='verified-assessment',threads=0)
            (out/'photo-analysis-execution.json').write_text(json.dumps(evidence,ensure_ascii=False,indent=2),encoding='utf-8')
            (out/'photo-analysis-timings.json').write_text(json.dumps(dict(seconds=time.perf_counter()-began,cacheHit=True)),encoding='utf-8')
            return cached,choose_photos(cached,selected_url)
    timings['downloadAndCacheSeconds']=time.perf_counter()-began
    import threading
    sessions=threading.local()
    def foreground(original):
        row=dict(original)
        if row['reason']:return row
        if not hasattr(sessions,'segmenter'):sessions.segmenter=rembg.new_session('u2netp',providers=['CPUExecutionProvider'])
        with Image.open(out/row['file']) as image:
            rgb=ImageOps.exif_transpose(image).convert('RGB')
            from photo_preparation import u2netp_remove
            mask=np.asarray(u2netp_remove(rgb,sessions.segmenter))[:,:,3]
        ys,xs=np.where(mask>200)
        if len(xs)<100:row['reason']='no-whole-object-foreground';return row
        h,w=mask.shape;margin=max(2,min(h,w)*.005)
        edges=int(xs.min()<=margin)+int(xs.max()>=w-1-margin)+int(ys.min()<=margin)+int(ys.max()>=h-1-margin)
        row['foregroundReview']=dict(bounds=[int(xs.min()),int(ys.min()),int(xs.max()),int(ys.max())],cutEdges=edges,**silhouette_measures(mask>200,np.asarray(rgb)))
        if edges>=2:row['reason']='cropped-object-or-detail'
        return row
    old_threads=os.environ.get('OMP_NUM_THREADS');os.environ['OMP_NUM_THREADS']='2'
    try:
        with ThreadPoolExecutor(max_workers=workers) as pool:photos=list(pool.map(foreground,photos))
    finally:
        if old_threads is None:os.environ.pop('OMP_NUM_THREADS',None)
        else:os.environ['OMP_NUM_THREADS']=old_threads
    timings['preprocessingSeconds']=time.perf_counter()-began-timings['downloadAndCacheSeconds']
    def photo(path):
        with Image.open(path) as image:
            image=ImageOps.exif_transpose(image).convert('RGB');return image.copy()
    reference=photo(out/primary['file'])
    def ask(images,prompt,kind,asks):
        before=time.perf_counter()
        value=analyzer.ask(images,prompt,ASSOCIATION_SCHEMA if kind=='association' else feature_schema if kind=='construction' else DIRECTION_SCHEMA)
        asks.append(dict(kind=kind,seconds=time.perf_counter()-before))
        return value
    def assess(original):
            row=dict(original);asks=[]
            if row['reason']:return row,asks
            candidate=photo(out/row['file'])
            try:
                if row['sha256']==primary['sha256']:
                    association=dict(same_product=True,same_finish=True,same_configuration=True,confidence=1.0)
                else:
                    photo_context=dict(product=source['name'],selected_finish=variant['name'],reference_caption=primary['caption'],candidate_caption=row['caption'])
                    association=ask([reference,candidate],ASSOCIATION_PROMPT+' Product-page context (verify visually, do not assume it proves a match): '+json.dumps(photo_context,ensure_ascii=False),'association',asks)
                if not all(association[k] is True for k in ['same_product','same_finish','same_configuration']):
                    assessment=dict(association,whole_object=False,view='unknown');ok=False
                else:
                    direction=ask([candidate] if row['sha256']==primary['sha256'] else [reference,candidate],DIRECTION_PROMPT,'direction',asks)
                    assessment=dict(association,**{k:v for k,v in direction.items() if k!='confidence'})
                    assessment['confidence']=min(association['confidence'],direction['confidence'])
                    explicit=caption_view(row['caption'])
                    if explicit:
                        assessment['modelView']=assessment.get('view');assessment['view']=explicit;assessment['viewBasis']='explicit-gallery-caption-and-visual-product-match'
                    else:assessment['viewBasis']='visual-estimate'
                    ok=all(assessment[k] is True for k in ['same_product','same_finish','same_configuration','whole_object']) and assessment['view'] in VIEWS and type(assessment['confidence']) in (int,float) and .9<=assessment['confidence']<=1
            except (ValueError,KeyError,TypeError):assessment=dict(reason='analysis-schema-unresolved');ok=False
            row.update(assessment=assessment,eligible=ok,reason='' if ok else 'visual-association-or-view-unresolved')
            return row,asks
    try:
      with Analyzer(profile,out) as analyzer,ThreadPoolExecutor(max_workers=workers) as pool:
        for offset in range(0,len(photos),workers):
          for index,(row,asks) in enumerate(pool.map(assess,photos[offset:offset+workers]),offset):
            photos[index]=row;timings['asks'].extend(asks)
            status(f'複数写真を{workers}枚ずつ並列で確認しています（{index+1}/{len(photos)}枚）')
            (out/'photo-selection.json').write_text(json.dumps(dict(version=1,photos=photos),ensure_ascii=False,indent=2),encoding='utf-8')
      # Recheck a collapsed cabinet gallery using independent construction facts at
      # higher visual resolution. Keep the original strict product/finish/config gates.
      views={p['assessment']['view'] for p in photos if p.get('eligible')}
      if views=={'front'} and re.search(r'board|cabinet|chest|ボード|キャビネット|チェスト|箪笥',source['name'],re.I):
        status('写真の構造と掲載寸法を照合し、背面・側面の方向を再確認しています')
        review=out/'direction-review';review.mkdir(exist_ok=True)
        with Analyzer(profile,review,image_tokens=1024) as analyzer:
          asks=[];reference_features=ask([reference],CABINET_FEATURE_PROMPT,'construction',asks);timings['asks'].extend(asks)
          for row in photos:
            if not row.get('eligible') or caption_view(row['caption']):continue
            asks=[];facts=reference_features if row['sha256']==primary['sha256'] else ask([photo(out/row['file'])],CABINET_FEATURE_PROMPT,'construction',asks)
            timings['asks'].extend(asks);assessment=row['assessment'];assessment['constructionEvidence']=facts
            panel_view=cabinet_panel_view(source,reference_features,facts,row.get('foregroundReview',{}))
            if panel_view is not None:
                assessment['modelView']=assessment['view'];assessment['view']=panel_view
                assessment['viewBasis']='cabinet-construction-and-dimension-aspect'
                row['eligible']=panel_view in VIEWS
                row['reason']='' if row['eligible'] else 'end-view-handedness-unresolved'
      # Studio side profiles are common in galleries but the VLM tends to call them
      # cropped, another configuration, or even "front". Recover them only from
      # listed proportions on an uncut plain-background silhouette plus a visual
      # finish match; never from the VLM's product/configuration answer alone.
      reference_review=next((p.get('foregroundReview') for p in photos if p.get('sha256')==primary['sha256'] and p.get('foregroundReview')),None)
      sides=[row for row in photos if row.get('sha256')!=primary['sha256'] and side_candidate(source,row,reference_review)]
      # ADR-027: adding these to 2mv did not consistently help, so they are recorded,
      # and a side profile the VLM mislabeled (e.g. as "front") is withdrawn from the slots.
      for row in sides:
        assessment=row['assessment']
        assessment.update(modelView=assessment.get('view'),modelEligible=row['eligible'],modelReason=row['reason'],view='unknown',viewBasis=SIDE_BASIS)
        row['eligible']=False;row['reason']=SIDE_REASON
      # ADR-032: a view label must agree with the listed proportions. A side shows depth/height and a
      # front/back width/height; a high-angle or top view labelled "left" (AV board: aspect 3.96 against
      # depth/height 0.89) would otherwise be fed to the 2mv side slot and corrupt the shape.
      for row in photos:
        if row.get('eligible') and row.get('sha256')!=primary['sha256'] and view_proportion_mismatch(source,row):
          assessment=row['assessment']
          assessment.update(modelView=assessment.get('view'),modelEligible=True,modelReason=row['reason'],viewBasis='rejected-by-listed-proportions')
          row['eligible']=False;row['reason']=VIEW_PROPORTION_REASON
      # ADR-029: a staged main photo bakes props (plants, boxes) into shape and material.
      # For storage furniture, use an uncut plain-background front of the same finish
      # instead, only after its construction shows doors/drawers and no plain back panel.
      candidates=studio_front_candidates(source,photos,primary,reference_review)[:2]
      if candidates and re.search(CABINET_NAME,source['name'],re.I):
        status('部屋に置いた写真の代わりに、同じ仕上げの白背景の正面写真を確認しています')
        def confirm(row,ask_construction):
          # The cabinet recheck above may already hold the same 1024-token construction answer.
          facts=row['assessment'].get('constructionEvidence') or ask_construction(row)
          row['assessment']['shapeFrontEvidence']=facts
          if (facts['drawer_fronts'] or facts['cupboard_doors']) and not facts['solid_back_panel']:
            row['assessment'].update(shapeFront=True,shapeFrontBasis='studio-front-replaces-staged-main;construction-and-finish-color')
            return True
          return False
        if not any(confirm(row,lambda r:None) for row in candidates if row['assessment'].get('constructionEvidence')):
          pending=[row for row in candidates if not row['assessment'].get('constructionEvidence')]
          if pending:
            review=out/'front-review';review.mkdir(exist_ok=True)
            with Analyzer(profile,review,image_tokens=1024) as analyzer:
              def ask_construction(row):
                asks=[];facts=ask([photo(out/row['file'])],CABINET_FEATURE_PROMPT,'construction',asks);timings['asks'].extend(asks);return facts
              for row in pending:
                if confirm(row,ask_construction):break
      (out/'photo-selection.json').write_text(json.dumps(dict(version=1,photos=photos),ensure_ascii=False,indent=2),encoding='utf-8')
    finally:
        timings.update(seconds=time.perf_counter()-began,cacheHit=False)
        (out/'photo-analysis-timings.json').write_text(json.dumps(timings),encoding='utf-8')
    return photos,choose_photos(photos,selected_url)
