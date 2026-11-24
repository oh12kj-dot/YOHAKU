import os,subprocess,sys,time
W=os.path.dirname(os.path.abspath(__file__));B='C:/AI/App_Dev/YOHAKU/local-models/bench/';P=sys.executable
F=['-c','8192','--fit','on','--fit-target','700','--load-mode','none','--cache-ram','0'];U=['-ub','2048','-b','2048','--image-min-tokens','1120','--image-max-tokens','1120']
g26=('gemma4-26b/gemma-4-26B-A4B-it-UD-Q4_K_M.gguf','gemma4-26b/mmproj-F16.gguf');g12=('gemma4-12b/gemma-4-12b-it-qat-q4_0.gguf','gemma4-12b/mmproj-gemma-4-12b-it-qat-q4_0.gguf');q36=('qwen36-35b/Qwen3.6-35B-A3B-UD-IQ4_XS.gguf','qwen36-35b/mmproj-F16.gguf');q9=('qwen35-9b/Qwen3.5-9B-Q4_K_M.gguf','qwen35-9b/mmproj-F16.gguf')
q4=('qwen3vl-4b/Qwen3VL-4B-Instruct-Q8_0.gguf','../Qwen3-VL-4B-Instruct-GGUF/mmproj-Qwen3VL-4B-Instruct-Q8_0.gguf');q44=('../Qwen3-VL-4B-Instruct-GGUF/Qwen3VL-4B-Instruct-Q4_K_M.gguf',q4[1])
Q=[(t+'-H','truth2',m,e,0,a) for t,m,e,a in (('g4-26b-img',g26,1536,F+U),('g4-12b-img',g12,1536,F+U),('q36-35b',q36,1024,F),('q35-9b-q4',q9,1536,F),('q3vl4b-q8',q4,1536,F))]+[('q3vl4b-now-H','truth2',q44,448,0,F),('q3vl4b-now-s','truth',q44,448,0,F)]
for tag,tr,(m,p),e,th,a in Q:
    if os.path.exists(f'{W}/result-{tag}.json'):continue
    r=subprocess.run([P,'-X','utf8',W+'/bench.py',tag,B+m,B+p,str(e),str(th)]+a,capture_output=True,text=True,encoding='utf-8',env=dict(os.environ,SPLIT='1',TRUTH=tr));print(time.strftime('%H:%M'),tag,(r.stdout.strip() or r.stderr[-400:]),flush=True)
