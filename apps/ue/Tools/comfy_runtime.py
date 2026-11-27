"""One ComfyUI runtime per worker process, and the pinned files each generation role uses (ADR-043)."""
from pathlib import Path
import hashlib,json,sys
COMFY_REV='b5cc8830279eae909a59de030af1e50761c36751'
MODELS=json.loads((Path(__file__).parent/'generation-models.json').read_text(encoding='utf-8'))
_started=False;_verified={}

def model_path(profile,role):
    row=MODELS[role]
    root=Path(profile['localModels']) if row['root']=='local' else Path(profile['comfyRoot'])
    path=root/row['path']
    if not path.is_file():raise FileNotFoundError(f'生成モデルのファイルがありません: {path.name}')
    return path

def known_digest(path,profile):
    """SHA-256 of a large file; an unchanged file (path, size, time) is not hashed again (record in the cache root)."""
    path=Path(path);stat=path.stat();key=f'{path}|{stat.st_size}|{stat.st_mtime_ns}'
    record=Path(profile['_cacheRoot'])/'verified-models.json' if profile.get('_cacheRoot') else None
    known=dict(_verified)
    if record and record.is_file():
        try:known.update(json.loads(record.read_text(encoding='utf-8')))
        except (OSError,ValueError):pass
    sha=known.get(key)
    if sha is None:
        with path.open('rb') as f:sha=hashlib.file_digest(f,'sha256').hexdigest()
    if key not in _verified:
        _verified[key]=sha
        if record:
            known[key]=sha;record.parent.mkdir(parents=True,exist_ok=True)
            temp=record.with_suffix('.tmp');temp.write_text(json.dumps(known),encoding='utf-8');temp.replace(record)
    return sha

def verified_path(profile,role):
    """The model file, with its SHA-256 checked. An unchanged file (path, size, time) is not hashed again."""
    path=model_path(profile,role);stat=path.stat();key=f'{path}|{stat.st_size}|{stat.st_mtime_ns}'
    record=Path(profile['_cacheRoot'])/'verified-models.json' if profile.get('_cacheRoot') else None
    known=dict(_verified)
    if record and record.is_file():
        try:known.update(json.loads(record.read_text(encoding='utf-8')))
        except (OSError,ValueError):pass
    sha=known.get(key)
    if sha is None:
        with path.open('rb') as f:sha=hashlib.file_digest(f,'sha256').hexdigest()
    if sha!=MODELS[role]['sha256']:raise ValueError(f'生成モデルのチェックサムが一致しません: {path.name}')
    if key not in _verified:
        _verified[key]=sha
        if record:
            known[key]=sha;record.parent.mkdir(parents=True,exist_ok=True)
            temp=record.with_suffix('.tmp');temp.write_text(json.dumps(known),encoding='utf-8');temp.replace(record)
    return path

def start(profile):
    """Import ComfyUI once with its memory settings. Must run before anything else imports `comfy`."""
    global _started
    if _started:return
    import subprocess
    revision=subprocess.check_output(['git','-C',profile['comfyRoot'],'rev-parse','HEAD'],text=True).strip()
    assert revision==COMFY_REV,'ComfyUI code revision changed; run setup after integration review'
    sys.path.insert(0,profile['comfyRoot'])
    argv=sys.argv;sys.argv=['yohaku-generation','--reserve-vram',str(profile.get('reserveVramGB',1.0)),'--disable-all-custom-nodes']
    try:
        import comfy.options
        comfy.options.enable_args_parsing()
        import comfy.cli_args
    finally:sys.argv=argv
    _started=True

def release():
    """Free the GPU for the next model. Only one generation model is resident at a time."""
    if not _started:return
    import gc,comfy.model_management as mm
    mm.unload_all_models();gc.collect();mm.soft_empty_cache()
