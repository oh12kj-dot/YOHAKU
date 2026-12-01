"""UV baking of this reconstruction's neural color field; no external material reuse."""
import numpy as np
from numba import njit
from scipy.ndimage import distance_transform_edt, gaussian_filter
from PIL import Image

@njit(cache=False)
def textured_preview(points, faces, uv, atlas, lighting, width, height, perspective):
    """Draw the finished mesh from the fitted photo pose using its baked colour."""
    output = np.full((height, width, 3), 234, np.uint8)
    zbuffer = np.full((height, width), -np.inf)
    for a, b, c in faces:
        ax, ay, az = points[a]
        bx, by, bz = points[b]
        cx, cy, cz = points[c]
        denom = (by-cy)*(ax-cx)+(cx-bx)*(ay-cy)
        if abs(denom) < 1e-10:
            continue
        for y in range(max(0, int(np.floor(min(ay, by, cy)))), min(height-1, int(np.ceil(max(ay, by, cy))))+1):
            for x in range(max(0, int(np.floor(min(ax, bx, cx)))), min(width-1, int(np.ceil(max(ax, bx, cx))))+1):
                wa = ((by-cy)*(x-cx)+(cx-bx)*(y-cy))/denom
                wb = ((cy-ay)*(x-cx)+(ax-cx)*(y-cy))/denom
                wc = 1-wa-wb
                if min(wa, wb, wc) < -1e-5:
                    continue
                depth = wa*az+wb*bz+wc*cz
                if depth <= zbuffer[y, x]:
                    continue
                zbuffer[y, x] = depth
                if perspective:
                    wa, wb, wc = wa*az/depth, wb*bz/depth, wc*cz/depth
                u, v = wa*uv[a]+wb*uv[b]+wc*uv[c]
                ix = max(0, min(atlas.shape[1]-1, int(u*atlas.shape[1])))
                iy = max(0, min(atlas.shape[0]-1, int(v*atlas.shape[0])))
                shade = wa*lighting[a]+wb*lighting[b]+wc*lighting[c]
                for channel in range(3):
                    output[y,x,channel] = min(255, atlas[iy,ix,channel]*shade)
    return output

@njit(cache=False)
def raster_positions(vertices, faces, uv, resolution):
    position=np.zeros((resolution,resolution,3),np.float32)
    covered=np.zeros((resolution,resolution),np.uint8)
    for triangle in faces:
        a,b,c=triangle[0],triangle[1],triangle[2]
        ax,ay=uv[a,0]*resolution-.5,uv[a,1]*resolution-.5
        bx,by=uv[b,0]*resolution-.5,uv[b,1]*resolution-.5
        cx,cy=uv[c,0]*resolution-.5,uv[c,1]*resolution-.5
        denominator=(by-cy)*(ax-cx)+(cx-bx)*(ay-cy)
        if abs(denominator)<1e-10:continue
        for y in range(max(0,int(np.floor(min(ay,by,cy)))),min(resolution-1,int(np.ceil(max(ay,by,cy))))+1):
            for x in range(max(0,int(np.floor(min(ax,bx,cx)))),min(resolution-1,int(np.ceil(max(ax,bx,cx))))+1):
                wa=((by-cy)*(x-cx)+(cx-bx)*(y-cy))/denominator
                wb=((cy-ay)*(x-cx)+(ax-cx)*(y-cy))/denominator
                wc=1-wa-wb
                if wa>=-1e-5 and wb>=-1e-5 and wc>=-1e-5:
                    for k in range(3):position[y,x,k]=wa*vertices[a,k]+wb*vertices[b,k]+wc*vertices[c,k]
                    covered[y,x]=1
    return position,covered


def bake_maps(model,scene_code,mesh,out_dir,resolution=1024,material='estimated',seed=42):
    import torch,xatlas
    vertices=np.asarray(mesh.vertices,np.float32)
    triangles=np.asarray(mesh.faces,np.uint32)
    atlas=xatlas.Atlas();atlas.add_mesh(vertices,triangles)
    pack=xatlas.PackOptions();pack.resolution=resolution;pack.padding=6;pack.rotate_charts=True
    atlas.generate(pack_options=pack)
    mapping,faces,uv=atlas[0]
    raw=vertices[mapping]
    positions,mask=raster_positions(raw,np.asarray(faces,np.int64),uv,resolution)
    valid=mask.astype(bool)
    assert valid.sum()>resolution*resolution*.05
    colors=np.zeros((resolution,resolution,3),np.float32)
    with torch.inference_mode():
        points=torch.from_numpy(positions[valid]).to(scene_code.device)
        colors[valid]=model.renderer.query_triplane(model.decoder,points,scene_code)['color'].float().cpu().numpy()
        vertex_colors=model.renderer.query_triplane(model.decoder,torch.from_numpy(raw).to(scene_code.device),scene_code)['color'].float().cpu().numpy()
    nearest=distance_transform_edt(~valid,return_distances=False,return_indices=True)
    colors[~valid]=colors[nearest[0][~valid],nearest[1][~valid]]
    colors=np.clip(colors,0,1)
    # Map the generated input-facing frame to the editor's width/depth/height frame.
    canonical=raw[:,[1,0,2]]*np.array([-1,1,1],np.float32)
    low,high=canonical.min(axis=0),canonical.max(axis=0)
    luminance=colors@np.array([.2126,.7152,.0722],np.float32)
    local_detail=luminance-gaussian_filter(luminance,1.2)
    roughness=np.clip(.76+local_detail*.5,.58,.94)
    metallic=np.zeros((resolution,resolution),np.float32)
    surface_height=(positions[:,:,2]-low[2])/max(high[2]-low[2],1e-6)
    if material=='fabric-metal':
        metal=(surface_height<.18)&(luminance<.30)&valid
        roughness[metal]=.38;metallic[metal]=.85
    rng=np.random.default_rng(seed)
    weave=rng.normal(0,.012,(resolution,resolution)).astype(np.float32)
    height=local_detail*.035+weave
    dy,dx=np.gradient(height)
    normals=np.stack((-dx,dy,np.ones_like(dx)),axis=-1)
    normals/=np.maximum(np.linalg.norm(normals,axis=-1,keepdims=True),1e-8)
    normal_rgb=(normals*.5+.5)
    for name,pixels in [('base-color',colors),('normal',normal_rgb),('roughness',roughness),('metallic',metallic)]:
        data=np.rint(np.clip(pixels,0,1)*255).astype(np.uint8)
        # Atlas v=0 is its bottom edge, PNG row 0 and UE texture v=0 are the top edge.
        Image.fromarray(data[::-1]).save(out_dir/f'{name}.png')
    return canonical,np.asarray(faces,np.int64),np.column_stack((uv[:,0],1-uv[:,1])),np.clip(vertex_colors,0,1),{'coverage':float(valid.mean()),'textureResolution':resolution,'material':material,'estimated':['roughness','metallic-zones','microsurface-normal','unobserved-surfaces']}
