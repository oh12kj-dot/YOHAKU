from pathlib import Path
import sys,json
root=Path(__file__).resolve().parents[1]
sys.path[:0]=[str(root/'apps/ue/Tools'),str(root/'local-runtime/triposr_packages'),str(root/'local-runtime/python_packages')]
import numpy as np
from PIL import Image
from mesh_photo_camera import fit_mesh,silhouette
from photo_camera import camera_for,project
folder=Path(sys.argv[1]);target=Path(sys.argv[2]);target.mkdir(parents=True,exist_ok=True)
mesh=json.loads((folder/'mesh.json').read_text(encoding='utf-8'));v=np.array(mesh['vertices']);f=np.array(mesh['triangles']).reshape(-1,3)
manifest=json.loads((folder/'manifest.json').read_text(encoding='utf-8'));photo=manifest['inputs']['photos'][0]
rgba=np.asarray(Image.open(folder/photo['processedFile']).convert('RGBA'),float)/255
result=fit_mesh(rgba,v,f);(target/'fit.json').write_text(json.dumps(result,indent=2),encoding='utf-8')
if 'parameters' in result:
 mask=rgba[:,:,3]>.8;yy,xx=np.where(mask);extent=np.array([xx.min(),yy.min(),xx.max(),yy.max()],float)
 p=np.array(result['parameters']);p[5:]*=rgba.shape[0]/128
 camera=camera_for(p,v/np.ptp(v[:,2]),extent)
 xy,_=project(v/np.ptp(v[:,2]),camera);pred=silhouette(xy,f,rgba.shape[0])
 overlay=np.ones((*mask.shape,3),np.uint8)*255
 overlay[mask&~pred]=[40,180,60];overlay[pred&~mask]=[220,50,50];overlay[mask&pred]=[60,90,150]
 Image.fromarray(overlay).save(target/'silhouette.png')
 camera['target']=(np.array(camera['target'])*np.ptp(v[:,2])).tolist();camera['distance']*=np.ptp(v[:,2])
 (target/'candidate-camera.json').write_text(json.dumps(camera,indent=2),encoding='utf-8')
print(json.dumps({k:v for k,v in result.items() if k!='camera'}))
