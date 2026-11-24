"""Measure how well a local VLM reads furniture structure. usage: read_test.py MODEL MMPROJ EDGE OUT [extra llama args]"""
import sys,json,base64,io,subprocess,socket,time,urllib.request,os
from PIL import Image,ImageOps
model,proj,edge,out=sys.argv[1],sys.argv[2],int(sys.argv[3]),sys.argv[4];extra=sys.argv[5:]
SERVER=r'C:\AI\App_Dev\YOHAKU\local-runtime\llama-b12380-cuda12.4\llama-server.exe'
with socket.socket() as s:s.bind(('127.0.0.1',0));port=s.getsockname()[1]
log=open(out+'.log','wb');t0=time.time()
p=subprocess.Popen([SERVER,'-m',model,'--mmproj',proj,'--host','127.0.0.1','--port',str(port),'-c','8192','-np','1','--no-webui','--no-warmup','-t','8']+(extra or ['--fit','on','--fit-target','1024']),stdout=log,stderr=log,creationflags=0x08000000)
op=urllib.request.build_opener(urllib.request.ProxyHandler({}))
def ask(img,prompt,props):
    b=io.BytesIO();i=img.copy();i.thumbnail((edge,edge));i.save(b,'PNG')
    body=dict(messages=[dict(role='user',content=[dict(type='image_url',image_url=dict(url='data:image/png;base64,'+base64.b64encode(b.getvalue()).decode())),dict(type='text',text=prompt)])],temperature=0,seed=1,max_tokens=600,chat_template_kwargs=dict(enable_thinking=False),
        response_format=dict(type='json_schema',json_schema=dict(name='a',strict=True,schema=dict(type='object',properties=props,required=list(props),additionalProperties=False))))
    t=time.time();r=json.load(op.open(urllib.request.Request(f'http://127.0.0.1:{port}/v1/chat/completions',data=json.dumps(body).encode(),headers={'Content-Type':'application/json'}),timeout=900))
    try:return json.loads(r['choices'][0]['message']['content']),round(time.time()-t,1)
    except Exception as e:return dict(error=str(e),raw=r['choices'][0]['message']['content'][:200]),round(time.time()-t,1)
try:
    while True:
        if p.poll() is not None:raise SystemExit('server died')
        try:
            if op.open(f'http://127.0.0.1:{port}/health',timeout=1).status==200:break
        except OSError:time.sleep(.3)
        if time.time()-t0>600:raise SystemExit('timeout')
    res=dict(model=model,edge=edge,startup=round(time.time()-t0,1),photos={})
    pt=dict(type='array',items=dict(type='integer',minimum=0,maximum=1000),minItems=2,maxItems=2)
    for n in range(3600,3605):
        im=ImageOps.exif_transpose(Image.open(f'C:/Users/oh12k/Desktop/IMG_{n}.jpeg')).convert('RGB');r={}
        r['corners']=ask(im,'The main object is one wooden table. Give the four outer corners of its TABLE TOP surface as points [x,y] in relative coordinates from 0 to 1000 (x left to right, y top to bottom): far_left, far_right, near_right, near_left.',dict(far_left=pt,far_right=pt,near_right=pt,near_left=pt))
        r['box']=ask(im,'Give the bounding box of the whole wooden table (top and all legs) only, excluding every other object, in relative coordinates 0 to 1000.',dict(bbox=dict(type='array',items=dict(type='integer',minimum=0,maximum=1000),minItems=4,maxItems=4)))
        r['side']=ask(im,'This table is 80 cm wide and 60 cm deep. A drawer with a knob is in the middle of one LONG side. Which side of the table is nearest to the camera?',dict(nearest=dict(type='string',enum=['long_side_with_drawer','long_side_without_drawer','short_side'])))
        r['parts']=ask(im,'Describe the construction of the wooden table.',dict(legs_total=dict(type='integer'),leg_shape=dict(type='string',enum=['straight_square','tapered_square','round','tapered_round','panel','pedestal']),drawers=dict(type='integer'),knobs=dict(type='integer'),top_corner=dict(type='string',enum=['sharp','cut_diagonally','rounded']),apron=dict(type='boolean')))
        res['photos'][n]=r;print(n,json.dumps(r),flush=True)
    json.dump(res,open(out+'.json','w'),indent=1);print('startup',res['startup'])
finally:p.terminate()
