"""Bounded, private local llama.cpp vision worker. No external inference service."""
from pathlib import Path
import base64,hashlib,io,json,os,socket,subprocess,time,urllib.request,urllib.error,secrets,math
from types import MappingProxyType
# ADR-040: under load from other programs the model took over 90 s to start; the material step then fell back to a
# plain colour material (Porto and PSF lost their wood and leather). Waiting longer only costs time when loaded.
ANALYZER_STARTUP_SECONDS=240
ANALYZER_ANSWER_SECONDS=180

MODEL_HASH='66358cb18bb6b3b1b6675aa412c7a88ef01d228f481184d13668e5201c730a0a'
PROJECTOR_HASH='30ba2c7dd3127a4561b6cba9d13d0f711c91bdb38742e2f56d73c8cb596bd06d'
REVISION='1cd86afb9a95c410a6038ab3b40d8b578c892266'
from comfy_runtime import MODELS as _PINNED
GEMMA_HASH=_PINNED['photoModel']['sha256'];GEMMA_PROJECTOR_HASH=_PINNED['photoProjector']['sha256'];GEMMA_REVISION=_PINNED['photoModel']['revision']
# ADR-043: measured on 494 questions. Gemma keeps too few image tokens by default; 1120 needs the larger batch.
GEMMA_EDGE=1536;GEMMA_IMAGE_TOKENS=1120;GEMMA_CONTEXT=8192
MODEL_REGISTRY=MappingProxyType({
    (MODEL_HASH,PROJECTOR_HASH):('Qwen/Qwen3-VL-4B-Instruct-GGUF',REVISION),
    (GEMMA_HASH,GEMMA_PROJECTOR_HASH):('google/gemma-4-12B-it-qat-q4_0-gguf',GEMMA_REVISION),
    ('67d1659bfe71b89d50b45a4ad1a9e5b997e5bb16ce5da66a6a6167abd569e9e2','c6ba85508d82f42590e6eb77d5340369ab6fecf107a7561d809523d8aa5f3bfd'):('Qwen/Qwen3-VL-8B-Instruct-GGUF','f982a07559d4a2f6c8744d840bf6fccab30eea96'),
})

def is_gemma(profile):
    return Path(profile.get('photoAnalysisModel','')).name==Path(_PINNED['photoModel']['path']).name

def settings(profile,image_tokens=None):
    if is_gemma(profile):
        return dict(context=GEMMA_CONTEXT,parallel=1,fitMarginMiB=700,gpuLayers='fit',imageMaxPixels=GEMMA_EDGE**2,imageEdge=GEMMA_EDGE,imageTokens=GEMMA_IMAGE_TOKENS)
    edge=profile.get('photoAnalysisImageEdge',448)
    assert type(edge) is int and edge in (448,768,1024),'写真解析の画像サイズは448、768、1024のいずれかです。'
    parallel=profile.get('photoAnalysisParallel',2)
    # 3 measured 22% faster than 2 with identical answers on RTX 4060 Ti 8GB; 4 pushed layers off the GPU (35x slower).
    assert type(parallel) is int and 1<=parallel<=3,'写真解析の同時実行数は1〜3です。'
    assert image_tokens is None or (type(image_tokens) is int and image_tokens==1024),'画像トークン数が不正です。'
    return dict(context=4096*parallel,parallel=parallel,fitMarginMiB=2048,
        gpuLayers=profile.get('photoAnalysisGpuLayers','auto'),imageMaxPixels=edge*edge,imageEdge=edge,
        imageTokens=image_tokens,directionReviewTokens=1024)

def digest(path):
    with Path(path).open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()

def identity(profile):
    model=Path(profile['photoAnalysisModel']);projector=Path(profile['photoAnalysisProjector']);server=Path(profile['photoAnalysisServer'])
    # The 7 GB model is hashed once per file version, as the generators' models are (comfy_runtime.verified_path).
    from comfy_runtime import known_digest
    hashes=(known_digest(model,profile),known_digest(projector,profile))
    assert hashes in MODEL_REGISTRY,'写真解析モデルと画像エンコーダーの組み合わせが許可されていません。'
    model_name,revision=MODEL_REGISTRY[hashes]
    lock=json.loads((server.parent/'runtime-lock.json').read_text(encoding='utf-8'))
    for name,sha in lock['files'].items():
        assert Path(name).name==name and digest(server.parent/name)==sha,'写真解析ランタイムのチェックサムが一致しません。'
    return dict(model=model_name,revision=revision,checkpointHash=hashes[0],projectorHash=hashes[1],
        quantization='QAT Q4_0 / vision Q4_0' if is_gemma(profile) else 'Q4_K_M / vision Q8_0',runtime=lock,runtimeSettings=settings(profile),adapterHash=digest(__file__))

class Analyzer:
    def __init__(self,profile,out,image_tokens=None):
        self.profile=profile;self.out=Path(out);self.process=None;self.log=None;self.token=secrets.token_hex(24)
        self.image_tokens=image_tokens
        self.evidence=identity(profile);self.evidence['runtimeSettings']=settings(profile,image_tokens);self.started=time.perf_counter()
        self.http=urllib.request.build_opener(urllib.request.ProxyHandler({}))
    def __enter__(self):
        with socket.socket() as s:s.bind(('127.0.0.1',0));self.port=s.getsockname()[1]
        p=self.profile;parallel=p.get('photoAnalysisParallel',2)
        if is_gemma(p):
            args=[str(p['photoAnalysisServer']),'-m',str(p['photoAnalysisModel']),'--mmproj',str(p['photoAnalysisProjector']),
                  '--host','127.0.0.1','--port',str(self.port),'--api-key',self.token,'-c',str(GEMMA_CONTEXT),'-np','1','-t','8','-ub','2048','-b','2048',
                  '--image-min-tokens',str(GEMMA_IMAGE_TOKENS),'--image-max-tokens',str(GEMMA_IMAGE_TOKENS),
                  '--fit','on','--fit-target','700','--load-mode','none','--cache-ram','0','--no-webui','--no-warmup']
        else:
          args=[str(p['photoAnalysisServer']),'-m',str(p['photoAnalysisModel']),'--mmproj',str(p['photoAnalysisProjector']),
              '--host','127.0.0.1','--port',str(self.port),'--api-key',self.token,'-c',str(4096*parallel),'-np',str(parallel),'-t','6',
              '-b','512','-ub','256','--fit','on','--fit-target','2048','--no-webui','--no-warmup']
        if self.image_tokens is not None and not is_gemma(p):
            assert self.image_tokens==1024
            args+=['--image-min-tokens','1024','--image-max-tokens','1024']
            self.evidence['directionReviewTokens']=1024
        if p.get('photoAnalysisGpuLayers') is not None and not is_gemma(p):args+=['-ngl',str(p['photoAnalysisGpuLayers'])]
        self.log=(self.out/'photo-analysis-server.log').open('wb')
        try:
            self.process=subprocess.Popen(args,stdout=self.log,stderr=self.log,creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
            deadline=time.monotonic()+ANALYZER_STARTUP_SECONDS
            while time.monotonic()<deadline:
                if self.process.poll() is not None:raise RuntimeError('量子化写真解析モデルを起動できません。photo-analysis-server.logを確認してください。')
                try:
                    with self.http.open(f'http://127.0.0.1:{self.port}/health',timeout=1) as r:
                        if r.status==200:break
                except (OSError,urllib.error.URLError):time.sleep(.2)
            else:raise TimeoutError(f"写真解析モデルの起動が{ANALYZER_STARTUP_SECONDS}秒を超えました。")
            self.evidence.update(device='CUDA / llama.cpp',startupSeconds=time.perf_counter()-self.started)
            (self.out/'photo-analysis-execution.json').write_text(json.dumps(self.evidence,ensure_ascii=False,indent=2),encoding='utf-8')
            return self
        except BaseException:
            self.__exit__(None,None,None);raise
    def ask(self,images,prompt,schema,max_tokens=180):
        if type(max_tokens) is not int or not 32<=max_tokens<=2048:
            raise ValueError('写真解析の応答上限が不正です。')
        content=[]
        for i,image in enumerate(images):
            image=image.copy();edge=self.evidence['runtimeSettings']['imageEdge'];image.thumbnail((edge,edge));data=io.BytesIO();image.save(data,format='PNG')
            content.extend([dict(type='text',text='REFERENCE PHOTO' if i==0 and len(images)>1 else 'CANDIDATE PHOTO'),
                dict(type='image_url',image_url=dict(url='data:image/png;base64,'+base64.b64encode(data.getvalue()).decode('ascii')))])
        content.append(dict(type='text',text=prompt))
        body=dict(messages=[dict(role='user',content=content)],temperature=0,seed=42,max_tokens=max_tokens,
            response_format=dict(type='json_schema',json_schema=dict(name='photo_assessment',strict=True,schema=schema)),
            chat_template_kwargs=dict(enable_thinking=False),cache_prompt=True)
        request=urllib.request.Request(f'http://127.0.0.1:{self.port}/v1/chat/completions',
            data=json.dumps(body).encode(),headers={'Content-Type':'application/json','Authorization':'Bearer '+self.token})
        try:
            with urllib.request.build_opener(urllib.request.ProxyHandler({})).open(request,timeout=ANALYZER_ANSWER_SECONDS) as r:raw=r.read(65537)
        except TimeoutError as error:
            raise TimeoutError(f"写真解析AIの応答が{ANALYZER_ANSWER_SECONDS}秒以内に返りませんでした。GPUメモリ不足や他の処理による負荷の可能性があります。") from error
        assert len(raw)<=65536,'写真解析応答が上限を超えました。'
        result=json.loads(raw);choice=result['choices'][0]
        assert choice['finish_reason']=='stop','写真解析の応答が途中で終了しました。'
        value=json.loads(choice['message']['content']);validate(value,schema)
        return value
    def __exit__(self,*args):
        if self.process and self.process.poll() is None:
            self.process.terminate()
            try:self.process.wait(timeout=8)
            except subprocess.TimeoutExpired:self.process.kill();self.process.wait(timeout=5)
        if self.log:self.log.close()

def schema(properties):
    return dict(type='object',properties=properties,required=list(properties),additionalProperties=False)

def validate(value,schema):
    if not isinstance(value,dict) or set(value)!=set(schema['properties']):raise ValueError('写真解析応答の項目が一致しません。')
    for k,rule in schema['properties'].items():
        v=value[k];kind=rule['type']
        if kind=='boolean' and type(v) is not bool:raise ValueError('写真判定が真偽値ではありません。')
        if kind=='number' and (type(v) not in [int,float] or not math.isfinite(v) or not rule['minimum']<=v<=rule['maximum']):raise ValueError('写真判定の確信度が不正です。')
        if kind=='array' and (not isinstance(v,list) or not rule.get('minItems',0)<=len(v)<=rule.get('maxItems',64)):raise ValueError('写真解析応答の配列が不正です。')
        if kind=='array' and rule['items'].get('type')=='integer' and any(type(x) is not int or not rule['items']['minimum']<=x<=rule['items']['maximum'] for x in v):raise ValueError('写真解析応答の枠が不正です。')
        if kind=='string' and (not isinstance(v,str) or v not in rule['enum']):raise ValueError('写真の方向が確定していません。')

ASSOCIATION_SCHEMA=schema({k:dict(type='boolean') for k in ['same_product','same_finish','same_configuration']})
WHOLE_SCHEMA=schema(dict(whole_object=dict(type='boolean')))
BOX_SCHEMA=schema(dict(bbox=dict(type='array',minItems=4,maxItems=4,items=dict(type='integer',minimum=0,maximum=1000))))
