import sys;sys.path[:0]=['C:/AI/App_Dev/YOHAKU/local-runtime/triposr_packages','C:/AI/App_Dev/YOHAKU/local-runtime/python_packages']
import sys,time,numpy as np
import onnxruntime as ort
print(ort.__version__,ort.get_available_providers())
import os
for n,p,s in (('isnet','C:/AI/App_Dev/YOHAKU/local-models/triposr/segmentation/isnet-general-use.onnx',1024),('u2netp','C:/AI/App_Dev/YOHAKU/local-models/triposr/segmentation/u2netp.onnx',320)):
    if not os.path.exists(p):print(n,'missing');continue
    S=ort.InferenceSession(p,providers=['CPUExecutionProvider']);x=np.random.rand(1,3,s,s).astype(np.float32)
    S.run(None,{S.get_inputs()[0].name:x});t=time.time();[S.run(None,{S.get_inputs()[0].name:x}) for _ in range(3)];print(n,'CPU sec/image',round((time.time()-t)/3,2))
