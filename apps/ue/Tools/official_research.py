"""Bounded, source-specific official research. Unknown products and ambiguous units remain on hold."""
import datetime,hashlib,re,urllib.request,urllib.error
from html.parser import HTMLParser

LIMIT=128*1024

class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self,*args,**kwargs):return None

class Document(HTMLParser):
    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.parts=[];self.heading=[];self.hidden=0;self.in_heading=False
    def handle_starttag(self,tag,attrs):
        if tag in ('script','style'):self.hidden+=1
        if tag=='h1':self.in_heading=True
        if tag in ('br','p','div','li','h1'):self.parts.append('\n')
    def handle_endtag(self,tag):
        if tag in ('script','style'):self.hidden=max(0,self.hidden-1)
        if tag=='h1':self.in_heading=False
    def handle_data(self,data):
        if not self.hidden:
            self.parts.append(data)
            if self.in_heading:self.heading.append(data)

def fetch(url):
    record={'url':url,'retrievedAt':datetime.datetime.now(datetime.timezone.utc).isoformat()}
    try:
        request=urllib.request.Request(url,headers={'User-Agent':'YOHAKU product research/0.4','Accept':'text/html'})
        with urllib.request.build_opener(NoRedirect).open(request,timeout=8) as response:
            record['httpStatus']=response.status
            if response.headers.get_content_type()!='text/html':raise ValueError('not HTML')
            raw=response.read(LIMIT+1)
            if not 0<len(raw)<=LIMIT:raise ValueError('body limit')
            body=raw.decode('utf-8-sig',errors='strict')
            record.update({'sha256':hashlib.sha256(raw).hexdigest(),'bodyUtf8':body})
    except urllib.error.HTTPError as error:record['httpStatus']=error.code
    except Exception as error:record['error']=type(error).__name__
    return record

def parse(record,variant,retailer_mm):
    doc=Document();doc.feed(record.get('bodyUtf8',''))
    text=''.join(doc.parts);heading=' '.join(doc.heading)
    compact=re.sub(r'\s+',' ',heading).upper()
    if not ('PSF SOFA 2SEATER' in compact or 'PSF SOFA 2S' in compact):return None
    if not ('JOURNAL STANDARD' in text.upper() or 'ジャーナルスタンダード' in text):return None
    if 'online.parco.jp' in record['url'] and '直営店' not in text:return None
    body=re.search(r'【本体サイズ】([^【\n]+)',text)
    if not body:return None
    line=body.group(1).strip()
    values=[]
    for axis in ('幅','奥行','高さ'):
        match=re.search(axis+r'\s*([0-9]+(?:\.[0-9]+)?)',line)
        if not match:return None
        values.append(float(match.group(1)))
    unit_match=re.search(r'(?<![A-Za-z])(cm|mm)(?![A-Za-z])',line)
    unit=unit_match.group(1) if unit_match else 'not-stated'
    is_blue=variant=='blue-gray'
    variant_match=is_blue and 'BLUE GRAY' in compact
    if variant=='brown':variant_match=('ブラウン' in heading or 'BROWN' in compact)
    mm=[n*(10 if unit=='cm' else 1) for n in values] if unit!='not-stated' else None
    agreement=mm is not None and all(abs(a-b)<=1 for a,b in zip(mm,retailer_mm))
    if mm is not None and not agreement:status='conflict'
    elif unit=='not-stated':status='unit-review-required'
    elif not variant_match:status='variant-review-required'
    else:status='corroborated'
    material={}
    material_line=re.search(r'【素材】([^【\n]+)',text)
    if material_line:
        value=material_line.group(1)
        if 'ポリエステル' in value and 'ファブリック' in value:material['upholstery']='polyester'
        if 'アイアン' in value and 'フレーム' in value:material['frame']='iron'
        material['excerpt']=value[:500]
    reasons={'conflict':'公式資料と掲載寸法に差があります。採用を保留しています。',
        'unit-review-required':'直営店の寸法記載を取得しました。本体寸法の単位が明記されていないため、照合確定を保留しています。',
        'variant-review-required':'公式の同型資料を取得しました。色・仕様との対応確認が必要です。',
        'corroborated':'公式の商品・色・単位と掲載寸法が一致しました。形状と素材の品質確認は別に行います。'}
    return {'status':status,'summary':reasons[status],'title':heading[:500],'variantMatched':variant_match,
        'dimensions':{'values':values,'unit':unit,'sizeMm':mm,'excerpt':line[:500]},'materials':material}

def research(source,variant_name,fetcher=fetch):
    report={'version':1,'status':'unsupported','summary':'この商品の公式資料は自動照合に未対応です。掲載寸法のまま、採用前の試作として保持します。','sources':[]}
    name=re.sub(r'\s+',' ',source.get('name','')).upper()
    if source.get('productId')!='106294' or 'PSF SOFA 2P' not in name or 'JOURNAL STANDARD' not in name:return report
    variant='blue-gray' if variant_name=='ブルーグレー' else 'brown' if variant_name=='ブラウン' else None
    if not variant:return report
    sku='24700960001070' if variant=='blue-gray' else '21700960004670'
    urls=['https://baycrews.jp/item/detail/js-furniture/furniture/'+sku,
          'https://online.parco.jp/shop/g/gP009802-00990/']
    retailer=[source['dimensions'][k] for k in ('widthMm','depthMm','heightMm')]
    report['status']='unavailable'
    report['summary']='公式資料を取得できませんでした。掲載寸法を正式な照合済みへ変更していません。'
    for url in urls:
        record=fetcher(url);report['sources'].append(record)
        if record.get('httpStatus')!=200 or 'bodyUtf8' not in record:continue
        parsed=parse(record,variant,retailer)
        if parsed:
            report.update(parsed)
            if parsed['status'] in ('corroborated','conflict'):break
    return report
