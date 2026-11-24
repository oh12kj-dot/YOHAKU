"""Estimate one pinhole camera for a strongly orthogonal furniture photograph."""
import numpy as np
from scipy.ndimage import distance_transform_edt,map_coordinates,binary_erosion
from scipy.optimize import least_squares
from scipy.spatial import ConvexHull
from skimage.feature import canny
from skimage.transform import probabilistic_hough_line

def basis(azimuth,elevation,roll):
 a,e,r=np.deg2rad([azimuth,elevation,roll]);normal=np.array([np.sin(a)*np.cos(e),np.cos(a)*np.cos(e),np.sin(e)])
 right=np.array([np.cos(a),-np.sin(a),0.]);up=np.cross(right,normal)
 return normal,right*np.cos(r)+up*np.sin(r),up*np.cos(r)-right*np.sin(r)

def project(points,camera):
 p=np.asarray(points)-np.asarray(camera['target']);normal=np.array(camera['normal']);right=np.array(camera['right']);up=np.array(camera['up'])
 z=camera['distance']-p@normal
 return np.column_stack([camera['center'][0]+camera['focal']*(p@right)/z,camera['center'][1]-camera['focal']*(p@up)/z]),z

def to_world(camera,forward,right):
 result=dict(camera);forward=np.asarray(forward);right=np.asarray(right);up=np.array([0,0,1])
 for key in ['normal','right','up','target']:
  local=np.asarray(camera[key]);result[key]=(local[0]*right+local[1]*forward+local[2]*up).tolist()
 return result

def box_vertices(dimensions):
 w,d,h=np.asarray(dimensions,np.float64)
 return np.array([[x,y,z] for z in [0.,h] for y in [-d/2,d/2] for x in [-w/2,w/2]])

EDGES=np.array([[i,j] for i in range(8) for j in range(i+1,8) if (i^j) in [1,2,4]])

def visible_edges(azimuth,elevation):
 result=[]
 for i,j in EDGES:
  front=(i&2)!=0 and (j&2)!=0
  side=((i&1)!=0 and (j&1)!=0) if azimuth>=0 else ((i&1)==0 and (j&1)==0)
  top=(i&4)!=0 and (j&4)!=0 and elevation>0
  if front or side or top:result.append([i,j])
 return np.array(result)

def camera_for(parameters,vertices,extent,ratio=1.):
 az,el,roll,logdistance,scale,dx,dy=parameters;normal,right,up=basis(az,el,roll)
 target=np.array([0.,0.,(vertices[:,2].max()+vertices[:,2].min())/2]);distance=np.exp(logdistance)
 camera=dict(target=target.tolist(),normal=normal.tolist(),right=right.tolist(),up=up.tolist(),distance=distance,focal=1.,center=[0.,0.])
 xy,z=project(vertices,camera)
 if z.min()<=.05:raise ValueError('camera intersects proxy')
 x0,y0,x1,y1=extent;focal=(y1-y0)/np.ptp(xy[:,1])*scale
 camera.update(focal=float(focal*ratio),center=[float(((x0+x1)/2+dx-(xy[:,0].max()+xy[:,0].min())/2*focal)*ratio),float(((y0+y1)/2+dy-(xy[:,1].max()+xy[:,1].min())/2*focal)*ratio)])
 return camera

def polygon_distance(points,polygon):
 a=polygon;b=np.roll(polygon,-1,axis=0);ab=b-a
 t=np.clip(np.sum((points[:,None,:]-a[None,:,:])*ab[None,:,:],axis=2)/np.maximum(np.sum(ab*ab,axis=1),1e-12),0,1)
 return np.sqrt(np.min(np.sum((points[:,None,:]-(a[None,:,:]+t[:,:,None]*ab[None,:,:]))**2,axis=2),axis=1))

def _fit_orthogonal(photo,dimensions,alignment,mesh_vertices=None):
 from PIL import Image
 # Work at a bounded resolution, while retaining camera coordinates for the
 # original prepared image. Original RGB is composited only for edge evidence.
 original_size=photo.shape[0];size=256
 rgba=np.asarray(Image.fromarray(np.uint8(np.clip(photo,0,1)*255)).resize((size,size)),np.float64)/255
 mask=rgba[:,:,3]>.8;ys,xs=np.where(mask)
 if len(xs)<500:return dict(accepted=False,reason='insufficient-foreground')
 if not alignment.get('applied') and not alignment.get('cameraGeometryConfirmed',False):return dict(accepted=False,reason='orthogonal-geometry-not-confirmed')
 rgb=rgba[:,:,:3]*rgba[:,:,3,None]+1-rgba[:,:,3,None];gray=rgb@np.array([.2126,.7152,.0722])
 edges=canny(gray,sigma=1.2,low_threshold=.05,high_threshold=.15)&binary_erosion(mask,iterations=1)
 lines=probabilistic_hough_line(edges,threshold=12,line_length=35,line_gap=5,rng=0)
 if len(lines)<5:return dict(accepted=False,reason='insufficient-straight-edge-support')
 edge_distance=distance_transform_edt(~edges)
 boundary=mask&~binary_erosion(mask);by,bx=np.where(boundary);target_boundary=np.column_stack([bx,by])[::max(1,len(bx)//220)]
 boundary_distance=distance_transform_edt(~boundary)
 dimensions=np.asarray(dimensions,np.float64);normalization=float(dimensions[2]);vertices=box_vertices(dimensions/normalization)
 extent=np.array([xs.min(),ys.min(),xs.max(),ys.max()],np.float64)
 steps=np.linspace(0,1,24);solutions=[]
 def residual(parameters):
  camera=camera_for(parameters,vertices,extent);xy,z=project(vertices,camera);polygon=xy[ConvexHull(xy).vertices]
  hull_samples=(polygon[:,None,:]*(1-steps[None,:,None])+np.roll(polygon,-1,axis=0)[:,None,:]*steps[None,:,None]).reshape(-1,2)
  # Convex hull vertex count stays six in the bounded non-frontal domain.
  # Use resampled perimeter to keep residual vector length fixed.
  lengths=np.linalg.norm(np.roll(polygon,-1,axis=0)-polygon,axis=1);ends=np.cumsum(lengths);ts=np.linspace(0,ends[-1],120,endpoint=False)
  indexes=np.searchsorted(ends,ts);starts=np.r_[0,ends[:-1]];fraction=(ts-starts[indexes])/lengths[indexes]
  hull_samples=polygon[indexes]*(1-fraction[:,None])+np.roll(polygon,-1,axis=0)[indexes]*fraction[:,None]
  chosen=visible_edges(parameters[0],parameters[1]);segments=xy[chosen]
  samples=(segments[:,0,None,:]*(1-steps[None,:,None])+segments[:,1,None,:]*steps[None,:,None]).reshape(-1,2)
  outside=np.maximum(np.maximum(-samples,samples-(size-1)),0).sum(1)
  edge_res=map_coordinates(edge_distance,[samples[:,1],samples[:,0]],order=1,mode='constant',cval=50)+outside
  silhouette_res=map_coordinates(boundary_distance,[hull_samples[:,1],hull_samples[:,0]],order=1,mode='constant',cval=50)
  return np.r_[edge_res*.7,silhouette_res,polygon_distance(target_boundary,polygon),parameters[5:]*.1]
 lower=[-70,2,-8,np.log(3),.85,-12,-12];upper=[70,45,8,np.log(35),1.1,12,12]
 for az,distance in [(a,d) for a in [-40.,-20.,20.,40.] for d in [6.,25.]]:
  initial=[az,15.,0.,np.log(distance),1.,0.,0.]
  try:
   result=least_squares(residual,initial,bounds=(lower,upper),loss='soft_l1',f_scale=2.,max_nfev=90,diff_step=.002)
   score=float(np.mean(np.minimum(residual(result.x)**2,100)))
   solutions.append((score,result.x))
  except (ValueError,np.linalg.LinAlgError):continue
 if not solutions:return dict(accepted=False,reason='camera-fit-failed')
 solutions.sort(key=lambda s:s[0]);score,parameters=solutions[0]
 camera=camera_for(parameters,vertices,extent);xy,_=project(vertices,camera);polygon=xy[ConvexHull(xy).vertices]
 from skimage.draw import polygon as draw_polygon
 prediction=np.zeros_like(mask);ry,rx=draw_polygon(polygon[:,1],polygon[:,0],shape=mask.shape);prediction[ry,rx]=True
 iou=float(np.sum(prediction&mask)/max(1,np.sum(prediction|mask)))
 report=dict(accepted=False,reason='',silhouetteIoU=iou,robustPixelRms=float(np.sqrt(score)),straightLines=len(lines),azimuthDegrees=float(parameters[0]),elevationDegrees=float(parameters[1]),rollDegrees=float(parameters[2]),fitResolution=size)
 if iou<.88 or np.sqrt(score)>3.5:report['reason']='camera-reprojection-not-reliable';return report
 # Competing opposite-side poses must have clearly worse fit.
 opposite=[s for s,p in solutions if np.sign(p[0])!=np.sign(parameters[0])]
 if opposite and min(opposite)<score*1.3+.15:report['reason']='ambiguous-visible-side';return report
 camera=camera_for(parameters,vertices,extent)
 if mesh_vertices is not None:
  # The neural surface can sit inside its extrema (feet/bevels). Refine only
  # uniform focal scale and image center against the actual mesh contour;
  # retain the pose constrained by the straight edge families above.
  actual=np.asarray(mesh_vertices,np.float64)/normalization
  actual=actual[ConvexHull(actual).vertices]
  projected,_=project(actual,camera);hull=projected[ConvexHull(projected).vertices]
  center=np.array([size/2,size/2])
  def contour_residual(p):
   polygon=(hull-center)*p[0]+center+p[1:]
   lengths=np.linalg.norm(np.roll(polygon,-1,axis=0)-polygon,axis=1);ends=np.cumsum(lengths);ts=np.linspace(0,ends[-1],160,endpoint=False)
   indexes=np.searchsorted(ends,ts);starts=np.r_[0,ends[:-1]];t=(ts-starts[indexes])/lengths[indexes]
   points=polygon[indexes]*(1-t[:,None])+np.roll(polygon,-1,axis=0)[indexes]*t[:,None]
   return np.r_[map_coordinates(boundary_distance,[points[:,1],points[:,0]],order=1,mode='constant',cval=50),polygon_distance(target_boundary,polygon)]
  refined=least_squares(contour_residual,[1.,0.,0.],bounds=([.9,-12,-12],[1.12,12,12]),loss='soft_l1',f_scale=2,max_nfev=70,diff_step=.002)
  scale,dx,dy=refined.x;camera['focal']*=float(scale)
  camera['center']=((np.array(camera['center'])-center)*scale+center+[dx,dy]).tolist()
  report['actualMeshFraming']=dict(scale=float(scale),offsetPixels=[float(dx),float(dy)],rms=float(np.sqrt(np.mean(contour_residual(refined.x)**2))))
 camera['focal']*=original_size/size;camera['center']=(np.array(camera['center'])*original_size/size).tolist()
 camera['target']=(np.array(camera['target'])*normalization).tolist();camera['distance']*=normalization
 report.update(accepted=True,reason='silhouette-and-straight-edges-agree',camera=camera)
 return report

def fit(photo,dimensions,alignment,mesh_vertices=None,mesh_faces=None,boundary_limits=(1.5,4)):
 report=_fit_orthogonal(photo,dimensions,alignment,mesh_vertices)
 if report['accepted'] or mesh_vertices is None or mesh_faces is None:return report
 from mesh_photo_camera import fit_mesh
 actual=fit_mesh(photo,mesh_vertices,mesh_faces,boundary_limits=boundary_limits)
 actual['orthogonalAttempt']={k:v for k,v in report.items() if k!='camera'}
 return actual
