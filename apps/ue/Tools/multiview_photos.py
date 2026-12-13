"""Bounded gallery collection and local visual assessment of real product photographs."""
from pathlib import Path
from datetime import datetime, timezone
from email.utils import parsedate_to_datetime
import hashlib,json,math,re,urllib.error,urllib.request,time
from concurrent.futures import ThreadPoolExecutor

ASSOCIATION_PROMPT=('Compare the REFERENCE PHOTO with the CANDIDATE PHOTO. '
    'same_product: it is the same furniture model. same_finish: same wood colour and same fabric, leather or panel colour, ignoring lighting. same_configuration: same size and number of seats, without an extra or missing attached piece. '
    'Different upholstery or wood color means same_finish=false. Different size or an attached extra furniture piece means same_configuration=false. '
    'The same furniture photographed from behind or from a narrow side is still the same product and configuration. '
    'Opening its existing doors or drawers does NOT change its configuration. A rear panel can have a simpler finish than the front; compare the visible frame and legs. '
    'Do not assume that gallery images all match.')
WHOLE_PROMPT=('Look at the edges of this photo and at the product. whole_object: true only if the complete product, from its top to the floor and from end to end, '
    'is inside the photo and large enough to judge its shape; false if any end is cut off or hidden behind people or other furniture, or it is a close-up of a detail, a material sample, a drawing with dimension lines or only a part.')
BOX_PROMPT='Give the bounding box of this whole product only, excluding every other object, in coordinates relative to the image from 0 to 1000 as [y_min, x_min, y_max, x_max].'

SINGLE_MODE='single-view-fallback'
SINGLE_WARNING='1方向の正面写真から生成。背面・側面の形状と材質は推定です。'

STUDIO_BACKGROUND_DEVIATION=12.0

def srgb_to_lab(rgb):
    """sRGB (0..1, any leading shape x 3) to CIELAB, D65 white. The one canonical implementation:
    other tools import this instead of copying it (the copies drifted on the 0..255 input scale)."""
    import numpy as np
    rgb=np.asarray(rgb,np.float64)
    c=np.where(rgb<=.04045,rgb/12.92,((rgb+.055)/1.055)**2.4)
    xyz=c@np.array([[.4124564,.2126729,.0193339],[.3575761,.7151522,.1191920],[.1804375,.0721750,.9503041]])
    t=xyz/np.array([.95047,1.,1.08883]);f=np.where(t>216/24389,np.cbrt(t),(24389/27*t+16)/116)
    return np.stack([116*f[...,1]-16,500*(f[...,0]-f[...,1]),200*(f[...,1]-f[...,2])],-1)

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

def retry_after_seconds(headers):
    value = headers.get('Retry-After', '').strip() if headers else ''
    if re.fullmatch(r'[0-9]{1,9}', value):
        return max(1, int(value))
    try:
        resume = parsedate_to_datetime(value)
        if resume.tzinfo is not None:
            return max(1, math.ceil((resume - datetime.now(timezone.utc)).total_seconds()))
    except (ValueError, TypeError, OverflowError):
        pass
    return None

PHOTO_WAIT_LIMIT=600      # seconds a gallery may wait in all on a site's rate limit before the job stops
PHOTO_BACKOFF=(10,20,40,60)  # waits (s) when the site names none; 60 after that
PHOTO_PACE=1.             # seconds between photo requests to a product site, one at a time

def patient_download(url, path, product, model_root, status, budget):
    """download(), waiting out the site's rate limit (HTTP 429) for as long as it asks, or a growing pause when it does
    not say, within budget['left'] seconds for the whole gallery. Every photo is needed: quality comes first, so the job
    stops rather than continuing without some of them."""
    attempt = 0
    while True:
        try:
            return download(url, path, product, model_root)
        except urllib.error.HTTPError as error:
            if error.code != 429:
                raise
            delay = retry_after_seconds(error.headers)
            error.close()
        if delay is None:
            delay = PHOTO_BACKOFF[min(attempt, len(PHOTO_BACKOFF)-1)]
        attempt += 1
        if delay > budget['left']:
            raise RuntimeError('商品サイトが写真の取得を一時制限しています（HTTP 429）。すべての写真がそろわないまま作ると品質が下がるため中止しました。数分おいてから再試行してください。') from None
        budget['left'] -= delay
        status(f'商品サイトが写真の取得を一時制限しています。{delay}秒待ってから続けます（すべての写真を取得します）')
        time.sleep(delay)

def gather_photo_files(gallery, selected_url, fetch, workers, out, pace=0.):
    """Every gallery photo, the selected one first. With `pace` (a product site) one request at a time, `pace` seconds
    apart, so the site is not asked for a burst of images."""
    main = next(i for i, entry in enumerate(gallery) if entry['url'] == selected_url)
    primary = fetch(gallery[main], True)
    assert primary.get('file'), '選択した仕様の主写真を使用できません。旧仕様・別仕様・接写の写真は代用しません。'
    rows = {main: primary}
    seen = {primary['sha256']}
    total = (out / primary['file']).stat().st_size
    remaining = [i for i in range(len(gallery)) if i != main]
    def one(i):
        if pace and not gallery[i].get('reason'):
            time.sleep(pace)
        return fetch(gallery[i], False)
    workers = 1 if pace else workers
    with ThreadPoolExecutor(max_workers=workers) as pool:
        for offset in range(0, len(remaining), workers):
            batch = remaining[offset:offset + workers]
            for i, row in zip(batch, pool.map(one, batch)):
                if row.get('file'):
                    total += (out / row['file']).stat().st_size
                    assert total <= 128*1024*1024, 'Gallery exceeds bounded image budget'
                    if row['sha256'] in seen:
                        row['reason'] = 'duplicate-photo'
                    seen.add(row['sha256'])
                rows[i] = row
    return [rows[i] for i in sorted(rows)], primary

def caption_rejection(caption,variant,variants):
    if any(word in caption for word in ['旧仕様','取扱いを終了','取扱い終了','サイズ違い','別サイズ','引出し','引き出し','生地','寸法図','脚を取り外','別売り','オットマン','カウチ']):return 'old-or-other-configuration-or-detail'
    for other in variants:
        if other['id']!=variant['id'] and other['name']!=variant['name'] and any(f'{p}：{other["name"]}' in caption for p in ['ウッド','カラー','張地']):return 'different-variant-caption'
    return ''

def configuration_rejection(reference_caption,candidate_caption):
    def fields(text):return dict(re.findall(r'([^：、]+)：([^、]+)',text))
    reference=fields(reference_caption);candidate=fields(candidate_caption)
    return 'different-configuration-caption' if any(k in candidate and candidate[k]!=v for k,v in reference.items()) else ''

ASSESSED_PHOTOS=6        # photos asked about (about 10 s each); plain-background ones first
BACKGROUND_WORTH=.3     # colour difference one unit of background unevenness is worth
BOX_AGREEMENT=.55        # cut-out against the AI's box of the product: below this other objects are in the cut-out

def gallery_side(row):
    """An explicit view caption is a scheduling hint, never evidence of identity."""
    caption=row.get('caption','').lower()
    if re.search(r'背面|後ろから|後方から|裏側|\b(?:back|rear) view\b',caption):return 'back'
    if re.search(r'真横|側面|横から|\bside view\b',caption):return 'side'
    return ''

def diverse_photos(photos):
    if not photos:return []
    first,*rest=photos
    priority=[]
    for view in ('back','side'):
        match=next((p for p in rest if gallery_side(p)==view),None)
        if match is not None: priority.append(match)
    # Untitled galleries can still have another view: use a changed silhouette aspect as a hint.
    others=[p for p in rest if p not in priority]
    if not priority and others:
        import math
        aspect=first.get('foregroundReview',{}).get('aspect',1.)
        difference=lambda p:abs(math.log(p.get('foregroundReview',{}).get('aspect',1.)/aspect))
        different=max(others,key=difference)
        if difference(different)>.2:priority.append(different)
    return [first]+priority+[p for p in others if p not in priority]

def assessment_order(photos,primary):
    """Photos worth asking about, most promising first: the main one, plain backgrounds, then the cut-out whose colour is
    nearest the main photo's (a staged room with other furniture joins other colours). A clearly different finish is
    never asked about; it cannot be used."""
    import numpy as np
    for p in photos:
        if p is not primary and not p['reason'] and not finish_color_match(primary['foregroundReview'],p['foregroundReview']):p['reason']='different-finish-colour'
    def rank(p):
        facts=p['foregroundReview'];colour=float(np.linalg.norm(np.array(facts['medianLab'])-np.array(primary['foregroundReview']['medianLab'])))
        return (p is not primary,facts['backgroundDeviation']>STUDIO_BACKGROUND_DEVIATION,colour+facts['backgroundDeviation']*BACKGROUND_WORTH)
    return diverse_photos(sorted([p for p in photos if not p['reason']],key=rank))

def choose_photos(photos,selected_url):
    """The one photo the shape is made from. The page's main photo wins unless it is staged (other furniture, people)
    and a plain-background photo of the same finish shows the whole product."""
    usable=[p for p in photos if p['eligible']]
    plain=lambda p:(p.get('foregroundReview') or {}).get('backgroundDeviation',1e9)<=STUDIO_BACKGROUND_DEVIATION
    rank=lambda p:(p['url']==selected_url and plain(p),not gallery_side(p),plain(p),p['url']==selected_url,(p.get('foregroundReview') or {}).get('foregroundShare',0))
    assert usable,'同じ商品・色・仕様の全体写真を確定できませんでした。別商品や接写は代用しません。'
    return dict(front=max(usable,key=rank))

def box_overlap(bounds,box):
    w=max(0,min(bounds[2],box[2])-max(bounds[0],box[0]));h=max(0,min(bounds[3],box[3])-max(bounds[1],box[1]))
    area=lambda q:max(1,(q[2]-q[0])*(q[3]-q[1]));return w*h/(area(bounds)+area(box)-w*h)

def collect(job,profile,out,status):
    began=time.perf_counter();timings=dict(asks=[])
    from PIL import Image,ImageOps
    from quantized_photo import Analyzer,ASSOCIATION_SCHEMA,WHOLE_SCHEMA,BOX_SCHEMA
    assert profile.get('photoAnalysisBackend')=='llama.cpp','量子化写真解析モデルの設定が必要です。'
    source=job['source'];variant=next(v for v in source['variants'] if v['id']==job['variantId'])
    gallery=variant.get('images',[])
    assert 1<=len(gallery)<=128,'写真の情報がありません。商品を読み込み直してください。'
    selected_url=variant['imageUrl']; assert any(p['url']==selected_url for p in gallery)
    reference_caption=next(p['caption'] for p in gallery if p['url']==selected_url)
    status('登録した写真の撮影方向を確認しています' if str(source.get('productId','')).startswith('own-') else '商品ページの複数写真を取得し、同じ色・仕様と撮影方向を確認しています')
    workers=profile.get('photoAnalysisParallel',2);budget=dict(left=PHOTO_WAIT_LIMIT)
    def fetch(entry, is_reference):
        assert set(entry)=={'id','url','caption'} and re.fullmatch('[0-9a-f]{32}',entry['id'])
        reason=caption_rejection(entry['caption'],variant,source['variants']) or configuration_rejection(reference_caption,entry['caption'])
        row=dict(entry,eligible=False,reason=reason)
        if not reason:
            file='input-'+entry['id']+'.bin';path=out/file
            digest=patient_download(entry['url'],path,source['productId'],profile.get('_modelRoot',''),status,budget)
            with Image.open(path) as image:
                assert 16<=image.width<=8192 and 16<=image.height<=8192 and image.width*image.height<=16000000
            row.update(file=file,sha256=digest)
        return row
    own=str(source.get('productId','')).startswith('own-')
    photos,primary=gather_photo_files(gallery,selected_url,fetch,workers,out,0. if own else PHOTO_PACE)
    (out/'source-image.bin').write_bytes((out/primary['file']).read_bytes())
    # A close-up can look like matching furniture to a VLM. Independently reject
    # foregrounds cut by multiple image borders before visual association.
    import sys
    sys.path.insert(0,profile['triposrPackages'])
    sys.path.insert(0,profile['simplificationPackages'])
    import numpy as np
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
    timings['rateLimitWaitSeconds']=PHOTO_WAIT_LIMIT-budget['left']
    from photo_preparation import cutout
    import segmentation
    def photo(path):
        with Image.open(path) as image:return ImageOps.exif_transpose(image).convert('RGB')
    def review(row,box=None):
        """Cut-out facts of one photo: bounds, cut edges, background plainness, colour."""
        rgb=photo(out/row['file']);mask=np.asarray(cutout(rgb,profile,box)[0])[:,:,3]
        ys,xs=np.where(mask>200)
        if len(xs)<100:return None
        h,w=mask.shape;margin=max(2,min(h,w)*.005)
        edges=int(xs.min()<=margin)+int(xs.max()>=w-1-margin)+int(ys.min()<=margin)+int(ys.max()>=h-1-margin)
        return dict(bounds=[int(xs.min()),int(ys.min()),int(xs.max()),int(ys.max())],cutEdges=edges,foregroundShare=float(len(xs)/mask.size),**silhouette_measures(mask>200,np.asarray(rgb)))
    status('写真から家具だけを切り抜いています')
    for row in photos:
        if row['reason']:continue
        facts=review(row)
        if facts is None:row['reason']='no-whole-object-foreground';continue
        row['foregroundReview']=facts
        if facts['cutEdges']>=2 and row['sha256']!=primary['sha256']:row['reason']='cropped-object-or-detail'
    segmentation.release()
    timings['preprocessingSeconds']=time.perf_counter()-began-timings['downloadAndCacheSeconds']
    assert primary.get('foregroundReview'),'選択した仕様の主写真から家具を切り抜けませんでした。'
    reference=photo(out/primary['file'])
    order=assessment_order(photos,primary)
    for row in order[ASSESSED_PHOTOS:]:row['reason']='enough-photos-assessed'
    order=order[:ASSESSED_PHOTOS]
    def ask(images,prompt,schema,kind):
        before=time.perf_counter();value=analyzer.ask(images,prompt,schema);timings['asks'].append(dict(kind=kind,seconds=round(time.perf_counter()-before,2)));return value
    title=f"The product is: {source['name']} ({variant['name']}). "
    try:
      with Analyzer(profile,out) as analyzer:
        for index,row in enumerate(order):
            status(f'写真が同じ商品・色か、全体が写っているかを確認しています（{index+1}/{len(order)}枚）')
            candidate=photo(out/row['file'])
            try:
                if row is primary:association=dict(same_product=True,same_finish=True,same_configuration=True)
                else:association=ask([reference,candidate],title+ASSOCIATION_PROMPT,ASSOCIATION_SCHEMA,'association')
                if not all(association.values()):assessment=dict(association,whole_object=False,view='unknown');ok=False
                else:
                    # Which side a photo shows is decided later by fitting its outline to the finished shape (ADR-043).
                    whole=ask([candidate],title+WHOLE_PROMPT,WHOLE_SCHEMA,'whole')['whole_object'] and row['foregroundReview']['cutEdges']<2
                    colour=row is primary or finish_color_match(primary['foregroundReview'],row['foregroundReview'])
                    assessment=dict(association,whole_object=whole,view='front',viewBasis='outline-registration',confidence=1.0);ok=whole and colour
                    if not colour:assessment['same_finish']=False
            except (ValueError,KeyError,TypeError):assessment=dict(reason='analysis-schema-unresolved');ok=False
            row.update(assessment=assessment,eligible=bool(ok),reason='' if ok else 'visual-association-or-whole-object-unresolved')
        chosen=choose_photos(photos,selected_url)['front']
        # Other furniture can be joined to the cut-out of a staged photo: the AI's box limits it to the product.
        status('切り抜く範囲を確認しています')
        q=ask([photo(out/chosen['file'])],title+BOX_PROMPT,BOX_SCHEMA,'box')['bbox']
        w,h=photo(out/chosen['file']).size;box=[q[1]*w/1000,q[0]*h/1000,q[3]*w/1000,q[2]*h/1000]
        chosen['productBox']=[round(x) for x in box]
        overlap=box_overlap(chosen['foregroundReview']['bounds'],box) if box[2]-box[0]>16 and box[3]-box[1]>16 else 1.
        chosen['boxOverlap']=round(overlap,3)
        if overlap>=BOX_AGREEMENT:
            # The same running model answers the material question (its cut-out is already in memory).
            from material_synthesis import prepare
            prepare(job,dict(profile,_analyzer=analyzer),out,chosen,status)
      if overlap<BOX_AGREEMENT:
        facts=review(chosen,chosen['productBox']);segmentation.release()
        if facts is not None and box_overlap(facts['bounds'],box)>overlap:chosen.update(cutBox=chosen['productBox'],foregroundReview=facts)
      (out/'photo-selection.json').write_text(json.dumps(dict(version=1,photos=photos),ensure_ascii=False,indent=2),encoding='utf-8')
    finally:
        timings.update(seconds=time.perf_counter()-began,cacheHit=False)
        (out/'photo-analysis-timings.json').write_text(json.dumps(timings),encoding='utf-8')
    return photos,dict(front=chosen)
