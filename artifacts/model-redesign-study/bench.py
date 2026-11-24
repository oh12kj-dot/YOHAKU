"""bench.py TAG MODEL MMPROJ EDGE THINK(0/1) [llama-server args] : reads 15 products, scores against truth.py, records speed and memory."""
import sys,json,subprocess,socket,time,urllib.request,base64,io,os,threading,ctypes
from PIL import Image,ImageOps
W=os.path.dirname(os.path.abspath(__file__));sys.path.insert(0,W);import importlib;G=importlib.import_module(os.environ.get('TRUTH','truth'))
tag,model,proj,edge,think=sys.argv[1],sys.argv[2],sys.argv[3],int(sys.argv[4]),sys.argv[5]=='1';extra=sys.argv[6:]
cat=json.load(open(W+('/catalog2.json' if G.__name__=='truth2' else '/catalog.json'),encoding='utf-8'))
def photo(n,i):
    f=f'C:/Users/oh12k/Desktop/IMG_{3600+i}.jpeg' if n=='dining' else cat[G.KEY.get(n,n)]['photos'][i][1]
    im=ImageOps.exif_transpose(Image.open(f)).convert('RGB');im.thumbnail((edge,edge));b=io.BytesIO();im.save(b,'JPEG',quality=95)
    return 'data:image/jpeg;base64,'+base64.b64encode(b.getvalue()).decode()
def name(n):return 'a wooden dining table with one drawer' if n=='dining' else cat[G.KEY.get(n,n)]['name'].replace('\n',' ')
class Mem(ctypes.Structure):_fields_=[('l',ctypes.c_ulong),('d',ctypes.c_ulong)]+[(x,ctypes.c_ulonglong) for x in 'abcdefg']
with socket.socket() as s:s.bind(('127.0.0.1',0));port=s.getsockname()[1]
log=open(f'{W}/{tag}.log','wb');t0=time.time();peak=dict(vram=0,ram=99.)
p=subprocess.Popen([r'C:\AI\App_Dev\YOHAKU\local-runtime\llama-b12380-cuda12.4\llama-server.exe','-m',model,'--mmproj',proj,'--port',str(port),'--host','127.0.0.1','-np','1','--no-webui','-t','8']+extra,stdout=log,stderr=log,creationflags=0x08000000)
def watch():
    while p.poll() is None:
        try:
            peak['vram']=max(peak['vram'],int(subprocess.run(['nvidia-smi','--query-gpu=memory.used','--format=csv,noheader,nounits'],capture_output=True,text=True).stdout))
            m=Mem();m.l=ctypes.sizeof(Mem);ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(m));peak['ram']=min(peak['ram'],round(m.b/1e9,1))
        except Exception:pass
        time.sleep(2)
threading.Thread(target=watch,daemon=True).start()
T=dict(n=0,sec=0.,gen=0,gms=0.,pn=0,pms=0.)
def ask(imgs,prompt,props):
    c=[dict(type='image_url',image_url=dict(url=x)) for x in imgs]
    if think:prompt+=' Answer with one JSON object with exactly these keys: '+json.dumps({k:v.get('enum',v['type']) for k,v in props.items()})
    body=dict(messages=[dict(role='user',content=c+[dict(type='text',text=prompt)])],temperature=0,seed=1,max_tokens=3000 if think else 400,chat_template_kwargs=dict(enable_thinking=think),cache_prompt=False)
    if not think:body['response_format']=dict(type='json_schema',json_schema=dict(name='a',strict=True,schema=dict(type='object',properties=props,required=list(props),additionalProperties=False)))
    t=time.time();r=json.load(urllib.request.urlopen(urllib.request.Request(f'http://127.0.0.1:{port}/v1/chat/completions',data=json.dumps(body).encode(),headers={'Content-Type':'application/json'}),timeout=900))
    k=r.get('timings',{});T['n']+=1;T['sec']+=time.time()-t;T['gen']+=k.get('predicted_n',0);T['gms']+=k.get('predicted_ms',0);T['pn']+=k.get('prompt_n',0);T['pms']+=k.get('prompt_ms',0)
    x=r['choices'][0]['message'].get('content') or ''
    try:return json.loads(x[x.rindex('{'):x.rindex('}')+1] if think else x)
    except ValueError:return {}
I=dict(type='integer',minimum=0,maximum=30)
SP=dict(category=dict(type='string',enum=['table','desk','cabinet','sofa_or_bench','chair','bed']),legs=I,leg_shape=dict(type='string',enum=['straight_square','tapered_square','round','tapered_round','turned','metal_bar','panel','none']),drawers=I,doors=I,open_compartments=I,seat_cushions=I,back_cushions=I,armrests=I,headboard=dict(type='boolean'),top_outline=dict(type='string',enum=['rectangle','rectangle_rounded_corners','cut_corners','half_round','oval_or_capsule','round','not_applicable']))
SQ='Look only at this one piece of furniture and describe how it is built. legs: total number of legs or feet including hidden ones. leg_shape: tapered means clearly narrower toward the floor; turned means lathe-turned with rings. drawers: pull-out drawers. doors: hinged, sliding or flap doors, including glass ones. open_compartments: open storage spaces without a door. back_cushions: separate cushions leaning on the back. armrests: number of armrests on the sides. top_outline: the outline of the top surface seen from above (half_round: one straight end and one round end; cut_corners: corners cut off diagonally).'
SPLIT=os.environ.get('SPLIT')
WQ='Look at the edges of this photo and at the product. whole: true only if the complete product, from its top to the floor and from end to end, is inside the photo and large enough to judge its shape; false if any end is cut off, or it is a close-up of a detail, a material sample, a drawing or only a part. sides: how many of its vertical faces (front, back, left end, right end) can be seen; 1 when the camera looks straight at one face. face: the face seen straight on when sides is 1, otherwise "corner" .'
VQ='How is this product shown? front: straight from the front; back: straight from behind; end: straight from its left or right short side; angled: from a corner so that two vertical sides are visible, or from above at an angle; not_whole: the product is not completely visible, it is a close-up, a part or only a material.'
PQ='Both photos show it, possibly in different finishes. Is the product in the second photo in the SAME finish (same wood colour, same fabric or leather or panel colour) as in the first photo? Ignore lighting differences and other objects.'
try:
    while True:
        if p.poll() is not None:sys.exit('server died, see log')
        try:
            if urllib.request.urlopen(f'http://127.0.0.1:{port}/health',timeout=1).status==200:break
        except OSError:time.sleep(.3)
        if time.time()-t0>900:sys.exit('startup timeout')
    load=time.time()-t0;res=dict(struct={},view={},pair=[],box=[]);ok={k:[0,0] for k in ('struct','view','pair','box')};per={};field={}
    def hit(k,n,v,f=None):
        for d,key in ((ok,k),(per,n))+(((field,f),) if f else ()):
            d.setdefault(key,[0,0]);d[key][0]+=v;d[key][1]+=1
    for n,(i,a) in G.STRUCT.items():
        r=ask([photo(n,i)],f'The product is: {name(n)}. '+SQ,SP);res['struct'][n]=r
        for k,v in a.items():
            g=(r.get('drawers',-9)+r.get('doors',-9)) if k=='closed_fronts' else r.get(k);hit('struct',n,int(g in v),k)
    for n,d in G.VIEW.items():
        for i,a in d.items():
            if SPLIT:
                r=ask([photo(n,i)],f'The product is: {name(n)}. '+WQ,dict(whole=dict(type='boolean'),sides=dict(type='integer',minimum=1,maximum=3),face=dict(type='string',enum=['front','back','short_end','corner'])));r['view']='not_whole' if r.get('whole') is False else ({'short_end':'end','corner':'angled'}.get(r.get('face'),r.get('face')) if r.get('sides')==1 else 'angled')
            else:r=ask([photo(n,i)],f'The product is: {name(n)}. '+VQ,dict(view=dict(type='string',enum=['front','back','end','angled','not_whole'])))
            res['view'][f'{n}{i}']=r.get('view');hit('view',n,int(r.get('view') in a),'view:'+a[0])
    for n,i,j,a in G.PAIR:
        r=ask([photo(n,i),photo(n,j)],f'The product is: {name(n)}. '+PQ,dict(same_finish=dict(type='boolean')))
        res['pair'].append((n,i,j,r.get('same_finish')));hit('pair',n,int(r.get('same_finish') is a),'same' if a else 'different')
    q=dict(type='array',items=dict(type='integer',minimum=0,maximum=1000),minItems=4,maxItems=4);gem='gemma' in model.lower()
    for (n,i),g in G.BOX.items():
        r=ask([photo(n,i)],f'The product is: {name(n)}. Give the bounding box of this whole product only, excluding every other object, in coordinates relative to the image from 0 to 1000 as '+('[y_min, x_min, y_max, x_max].' if gem else '[x_min, y_min, x_max, y_max].'),dict(bbox=q))
        b=r.get('bbox');b=b if isinstance(b,list) and len(b)==4 else [0,0,0,0]
        if gem:b=[b[1],b[0],b[3],b[2]]
        w=max(0,min(b[2],g[2])-max(b[0],g[0]))*max(0,min(b[3],g[3])-max(b[1],g[1]));u=max(1,(b[2]-b[0])*(b[3]-b[1])+(g[2]-g[0])*(g[3]-g[1])-w);v=w/u
        res['box'].append((n,i,b,round(v,2)));hit('box',n,int(v>=.7))
    out=dict(tag=tag,edge=edge,think=think,args=extra,load=round(load,1),score={k:f'{a}/{b}' for k,(a,b) in ok.items()},total=round(100*sum(a for a,b in ok.values())/sum(b for a,b in ok.values()),1),meanBoxIoU=round(sum(x[3] for x in res['box'])/len(res['box']),3),secPerQuestion=round(T['sec']/T['n'],2),genTps=round(T['gen']/max(T['gms'],1)*1000,1),promptTps=round(T['pn']/max(T['pms'],1)*1000),tokensPerAnswer=round(T['gen']/T['n']),peakVramMiB=peak['vram'],minFreeRamGB=peak['ram'],perProduct={k:f'{a}/{b}' for k,(a,b) in per.items()},field={k:f'{a}/{b}' for k,(a,b) in field.items()},answers=res)
    json.dump(out,open(f'{W}/result-{tag}.json','w',encoding='utf-8'),ensure_ascii=False,indent=1)
    print(json.dumps({k:v for k,v in out.items() if k not in('answers','perProduct','field')},ensure_ascii=False))
finally:p.terminate()
