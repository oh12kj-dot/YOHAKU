"""Room photos -> the look of the room, for "学ぶ" in the arrangement recommendation (ADR-044 section 14).

Reads up to 6 photos chosen by the user and writes ONE result file (`--out`): per photo the main colours (k-means in Lab), their lightness and
saturation, and - with the local Gemma model - the interior tastes and how much furniture the room holds. Nothing leaves the machine, the photos
are never copied or modified, and only the hash of each file NAME is kept (so the same photo is not counted twice).
`--no-ai` (or no `--profile`) gives the colours only."""
from pathlib import Path
import argparse,hashlib,json,sys,time
import numpy as np

SCHEMA=1
MAX_PHOTOS=6
TASTES=['natural','scandinavian','modern','minimal','industrial','vintage','japanese','midcentury','classic']
AMOUNTS=['few','normal','many']
CLUSTERS=5
MIN_SHARE=.03        # a colour under 3% of the picture is dropped
SAMPLE_EDGE=96       # the photo is reduced to at most 96 x 96 before the colours are counted
CHROMA_FULL=80.      # Lab chroma that counts as fully saturated (the same scale as the app's "saturation" feature)

def srgb_to_lab(rgb):
    c=np.asarray(rgb,float)/255.;lin=np.where(c<=.04045,c/12.92,((c+.055)/1.055)**2.4)
    xyz=lin@np.array([[.4124564,.2126729,.0193339],[.3575761,.7151522,.1191920],[.1804375,.0721750,.9503041]])
    t=xyz/np.array([.95047,1.,1.08883]);f=np.where(t>216/24389,np.cbrt(t),(24389/27*t+16)/116)
    return np.stack([116*f[...,1]-16,500*(f[...,0]-f[...,1]),200*(f[...,1]-f[...,2])],-1)

def name_hash(path):
    """Hash of the file NAME only (not the picture): what the app keeps to recognise a photo it has read."""
    return hashlib.sha256(Path(path).name.encode('utf-8')).hexdigest()

def load_pixels(path):
    from PIL import Image,ImageOps
    with Image.open(path) as image:
        image=ImageOps.exif_transpose(image).convert('RGB');image.thumbnail((SAMPLE_EDGE,SAMPLE_EDGE),Image.BILINEAR)
        return np.asarray(image,float).reshape(-1,3)

def kmeans(lab,k=CLUSTERS,iterations=24):
    """Deterministic k-means: the first centre is the pixel nearest the mean, the others are the pixel farthest from the centres so far."""
    n=len(lab);k=min(k,n)
    centres=[lab[int(np.argmin(((lab-lab.mean(0))**2).sum(1)))]]
    while len(centres)<k:
        d=np.min([((lab-c)**2).sum(1) for c in centres],axis=0)
        if d.max()<=1e-9:break
        centres.append(lab[int(np.argmax(d))])
    centres=np.array(centres,float)
    for _ in range(iterations):
        label=np.argmin(((lab[:,None,:]-centres[None,:,:])**2).sum(2),axis=1);moved=centres.copy()
        for i in range(len(centres)):
            if (label==i).any():moved[i]=lab[label==i].mean(0)
        if np.allclose(moved,centres,atol=1e-6):centres=moved;break
        centres=moved
    return np.argmin(((lab[:,None,:]-centres[None,:,:])**2).sum(2),axis=1),centres

def hex_of(rgb):
    r,g,b=[int(round(float(x))) for x in np.clip(rgb,0,255)];return f'#{r:02x}{g:02x}{b:02x}'

def read_colours(path):
    """{colours:[{hex,share,lab}], lightness, saturation}: lightness 0..1 is the share-weighted L/100 of the main colours, saturation 0..1 their
    chroma / 80 (clamped); both are on the scale of the app's look features."""
    rgb=load_pixels(path);lab=srgb_to_lab(rgb);label,centres=kmeans(lab)
    parts=[]
    for i in range(len(centres)):
        mask=label==i;share=float(mask.mean())
        if share>=MIN_SHARE:parts.append((share,hex_of(rgb[mask].mean(0)),centres[i]))
    if not parts:
        i=int(np.bincount(label).argmax());parts=[(1.,hex_of(rgb[label==i].mean(0)),centres[i])]
    total=sum(p[0] for p in parts);parts.sort(key=lambda p:(-p[0],p[1]))
    colours=[dict(hex=h,share=round(s/total,4),lab=[round(float(x),1) for x in c]) for s,h,c in parts]
    lightness=sum(s/total*float(c[0]) for s,h,c in parts)/100.
    saturation=sum(s/total*min(1.,float(np.hypot(c[1],c[2]))/CHROMA_FULL) for s,h,c in parts)
    return dict(colours=colours,lightness=round(min(1.,max(0.,lightness)),4),saturation=round(min(1.,max(0.,saturation)),4))

# ---------------------------------------------------------------- AI
def ai_schema(Q):
    return Q.schema(dict(taste_main=dict(type='string',enum=TASTES),taste_main_confidence=dict(type='number',minimum=0,maximum=1),
        taste_second=dict(type='string',enum=TASTES+['none']),taste_second_confidence=dict(type='number',minimum=0,maximum=1),
        amount=dict(type='string',enum=AMOUNTS)))

def ai_prompt():
    return ('This is a photo of a room. Judge the interior style of the room and how much furniture it holds.'
        '\ntaste_main / taste_second: interior styles that best describe the room ('+', '.join(TASTES)+'); taste_second may be none. Give a confidence from 0 to 1 for each.'
        '\namount: few (sparse, a lot of empty floor), normal, or many (crowded with furniture).')

def tastes_from_answer(answer,minimum=.4):
    out=[answer['taste_main']]
    if answer['taste_second'] not in ('none',answer['taste_main']) and float(answer['taste_second_confidence'])>=minimum:out.append(answer['taste_second'])
    return out

# ---------------------------------------------------------------- driver
def read_photo(path,ask=None):
    """One result object. `ask` is a callable (image) -> answer dict, or None for colours only."""
    result=dict(hash=name_hash(path),ok=False)
    try:
        result.update(read_colours(path))
    except Exception as error:
        result['error']=f'{type(error).__name__}: {error}';return result
    result.update(tastes=[],amount='',ok=True)
    if ask:
        try:
            from PIL import Image,ImageOps
            with Image.open(path) as image:answer=ask(ImageOps.exif_transpose(image).convert('RGB'))
            result.update(tastes=tastes_from_answer(answer),amount=answer['amount'])
        except Exception as error:
            print(f'AI skipped for {Path(path).name}: {error}',file=sys.stderr)
    return result

def run(photos,profile=None,use_ai=True):
    photos=[Path(p) for p in photos]
    if not 1<=len(photos)<=MAX_PHOTOS:raise ValueError(f'写真は1〜{MAX_PHOTOS}枚です。')
    report=dict(schema=SCHEMA,ai='off: --no-ai' if not use_ai else 'off: no --profile' if not profile else 'available',photos=[])
    ai=None
    if report['ai']=='available':
        try:
            sys.path.insert(0,str(Path(__file__).resolve().parent))
            import furniture_profile as FP
            ai=FP.Ai(profile).__enter__();report['ai']='on';schema=ai_schema(ai.Q)
        except Exception as error:report['ai']=f'off: {error}'
    try:
        ask=(lambda image:ai.analyzer.ask([image],ai_prompt(),schema,max_tokens=160)) if ai else None
        for path in photos:report['photos'].append(read_photo(path,ask))
    finally:
        if ai:ai.__exit__(None,None,None)
    return report

def write_json(path,value):
    path=Path(path);path.parent.mkdir(parents=True,exist_ok=True);temp=path.with_suffix(path.suffix+'.tmp')
    temp.write_text(json.dumps(value,ensure_ascii=False,indent=1,allow_nan=False),encoding='utf-8');temp.replace(path)

def main(argv=None):
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--photos',nargs='+',required=True);p.add_argument('--out',required=True)
    p.add_argument('--profile');p.add_argument('--no-ai',action='store_true')
    a=p.parse_args(argv);start=time.perf_counter()
    report=run(a.photos,a.profile,not a.no_ai);report['seconds']=round(time.perf_counter()-start,1)
    write_json(a.out,report)
    print(json.dumps(dict(ai=report['ai'],photos=len(report['photos']),ok=sum(1 for x in report['photos'] if x['ok'])),ensure_ascii=False))
    return 0

if __name__=='__main__':sys.exit(main())
