import sys,json,subprocess,socket,time,urllib.request,base64,io
from PIL import Image,ImageOps
model,proj=sys.argv[1:3];extra=sys.argv[3:]
with socket.socket() as s:s.bind(('127.0.0.1',0));port=s.getsockname()[1]
p=subprocess.Popen([r'C:\AI\App_Dev\YOHAKU\local-runtime\llama-b12380-cuda12.4\llama-server.exe','-m',model,'--mmproj',proj,'--port',str(port),'--host','127.0.0.1','-c','8192','-np','1','--no-webui','-t','8']+extra,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,creationflags=0x08000000)
t0=time.time()
try:
    while True:
        try:
            if urllib.request.urlopen(f'http://127.0.0.1:{port}/health',timeout=1).status==200:break
        except OSError:time.sleep(.2)
    print('load sec',round(time.time()-t0,1))
    for edge in (1024,1536):
        im=ImageOps.exif_transpose(Image.open('C:/Users/oh12k/Desktop/IMG_3602.jpeg')).convert('RGB');im.thumbnail((edge,edge));b=io.BytesIO();im.save(b,'PNG')
        body=dict(messages=[dict(role='user',content=[dict(type='image_url',image_url=dict(url='data:image/png;base64,'+base64.b64encode(b.getvalue()).decode())),dict(type='text',text='Describe every part of this table in detail.')])],temperature=0,max_tokens=300,cache_prompt=False)
        t=time.time();r=json.load(urllib.request.urlopen(urllib.request.Request(f'http://127.0.0.1:{port}/v1/chat/completions',data=json.dumps(body).encode(),headers={'Content-Type':'application/json'}),timeout=600));k=r.get('timings',{})
        print('edge',edge,'total sec',round(time.time()-t,1),'prompt tok',k.get('prompt_n'),'prompt tok/s',round(k.get('prompt_per_second',0)),'gen tok/s',round(k.get('predicted_per_second',0),1))
    print(subprocess.run(['nvidia-smi','--query-gpu=memory.used,memory.total','--format=csv,noheader'],capture_output=True,text=True).stdout.strip())
finally:p.terminate()
