"""Own one loopback Comfy process inside the existing sequential generation job."""
from pathlib import Path
import subprocess,socket,time,json,urllib.request,os,sys
from reconstruction_recipe import atomic_json

def generate(out,profile,source,roi,seed,status):
    out=Path(out);root=Path(profile['comfyRoot']);runtime=out/'material-runtime';runtime.mkdir(exist_ok=False)
    for name in ['input','output','user']:(runtime/name).mkdir()
    with socket.socket() as sock:sock.bind(('127.0.0.1',0));port=sock.getsockname()[1]
    endpoint=f'http://127.0.0.1:{port}';python=profile.get('python',sys.executable)
    command=[python,str(root/'main.py'),'--listen','127.0.0.1','--port',str(port),'--lowvram','--reserve-vram','2.5','--disable-comfy-compiler','--disable-all-custom-nodes','--disable-auto-launch','--input-directory',str(runtime/'input'),'--output-directory',str(runtime/'output'),'--user-directory',str(runtime/'user'),'--database-url','sqlite:///:memory:']
    flags=subprocess.CREATE_NO_WINDOW if os.name=='nt' else 0
    with (runtime/'server.log').open('wb') as log:
        process=subprocess.Popen(command,cwd=root,stdout=log,stderr=subprocess.STDOUT,creationflags=flags)
        try:
            atomic_json(runtime/'ownership.json',dict(pid=process.pid,ownerPid=os.getpid(),endpoint=endpoint,database='in-memory',state='starting'))
            deadline=time.monotonic()+90
            while True:
                if process.poll() is not None:raise RuntimeError('Local material runtime exited; see material-runtime/server.log')
                try:
                    with urllib.request.urlopen(endpoint+'/system_stats',timeout=1) as response:
                        if response.status==200:break
                except OSError:
                    if time.monotonic()>deadline:raise TimeoutError('Local material runtime startup timed out')
                    time.sleep(.5)
            status('接写からこのPCで素材を生成しています')
            with (runtime/'client.log').open('wb') as client_log:
                subprocess.run([python,str(Path(__file__).with_name('local_material_client.py')),str(source),str(out/'material-generation'),'--input-dir',str(runtime/'input'),'--comfy-root',str(root),'--endpoint',endpoint,'--seed',str(seed),'--roi',*map(str,roi)],stdout=client_log,stderr=subprocess.STDOUT,timeout=1500,check=True,creationflags=flags)
            return out/'material-generation'
        finally:
            if process.poll() is None:process.terminate()
            try:process.wait(timeout=15)
            except subprocess.TimeoutExpired:process.kill();process.wait()
            atomic_json(runtime/'ownership.json',dict(pid=process.pid,ownerPid=os.getpid(),endpoint=endpoint,database='in-memory',state='stopped',returnCode=process.returncode))
