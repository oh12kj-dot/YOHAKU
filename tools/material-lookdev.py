"""material-lookdev.py : finished products drawn with the app's own material (M_GeneratedPBR), for checking how leather,
fabric, wood and metal read. Study aid, not shipped.

1. python tools/material-lookdev.py --inputs FOLDER [FOLDER ...]   (writes Saved/MatLook/<name>/: model.obj, maps, views.json)
2. UnrealEditor.exe Yohaku.uproject -ExecutePythonScript=tools/material-lookdev.py -RenderOffscreen -unattended
   Writes Saved/MatLook/<name>/view-*.png: the shape photo's own camera, and close views.
Mesh as the app builds it (SceneProjection.cpp): millimetres / 10, the same UVs; the importer makes its own tangents."""
import sys,os,json
if '--inputs' in sys.argv:
    from pathlib import Path
    import shutil
    import numpy as np
    root=Path(__file__).resolve().parents[1];out=root/'apps/ue/Saved/MatLook';out.mkdir(parents=True,exist_ok=True);done=[]
    for folder in sys.argv[sys.argv.index('--inputs')+1:]:
        f=Path(folder);name=f.name;d=out/name;d.mkdir(exist_ok=True)
        m=json.loads((f/'mesh.json').read_text(encoding='utf-8'));v=np.array(m['vertices'],float)/10;t=np.array(m['triangles']).reshape(-1,3);uv=np.array(m['uvs'],float)
        glass=set(m.get('glass',[]))
        with open(d/'model.obj','w') as o:
            o.write('mtllib none\ns 1\n')
            # The importer turns Y around (right- to left-handed): written mirrored, it lands as the app places it.
            o.write(''.join(f'v {a:.4f} {-b:.4f} {c:.4f}\n' for a,b,c in v));o.write(''.join(f'vt {a:.6f} {1-b:.6f}\n' for a,b in uv))
            # Smooth vertex normals as the app makes them (area-weighted sum of its triangles), mirrored with the points.
            n=np.zeros_like(v);fn=np.cross(v[t[:,1]]-v[t[:,0]],v[t[:,2]]-v[t[:,0]])
            for k in range(3):np.add.at(n,t[:,k],fn)
            n/=np.maximum(np.linalg.norm(n,axis=1,keepdims=True),1e-12)
            if np.sum(n*(v-v.mean(0)))<0:n=-n
            o.write(''.join(f'vn {a:.5f} {-b:.5f} {c:.5f}\n' for a,b,c in n))
            o.write(''.join(f'f {a+1}/{a+1}/{a+1} {b+1}/{b+1}/{b+1} {c+1}/{c+1}/{c+1}\n' for i,(a,b,c) in enumerate(t) if i not in glass))
        for k in ('base-color','normal','roughness','metallic'):shutil.copy(f/(k+'.png'),d/(k.replace('-','_')+'.png'))
        cams=json.loads((f/'camera-fit-diagnostics.json').read_text(encoding='utf-8'));cam=cams[0].get('camera')
        views=[]
        if cam:
            n=np.array(cam['normal']);eye=(np.array(cam['target'])+n*cam['distance'])/10;fov=2*np.degrees(np.arctan(512/cam['focal']))
            views.append(dict(name='photo',eye=eye.tolist(),forward=(-n).tolist(),up=list(cam['up']),fov=float(fov),size=1024))
        lo,hi=v.min(0),v.max(0);c=(lo+hi)/2;s=float(np.ptp(v,axis=0).max())
        for k,(az,el,zoom,h) in enumerate(((20,12,.45,.55),(-35,25,.35,.45),(160,15,.5,.5))):
            a,e=np.radians(az),np.radians(el);fwd=-np.array([np.sin(a)*np.cos(e),np.cos(a)*np.cos(e),np.sin(e)]);tgt=np.array([c[0],c[1],lo[2]+(hi[2]-lo[2])*h])
            views.append(dict(name=f'close{k}',eye=(tgt-fwd*s*1.6).tolist(),forward=fwd.tolist(),up=[0,0,1],fov=float(2*np.degrees(np.arctan(.5*zoom/1.6))),size=1024))
        (d/'views.json').write_text(json.dumps(dict(name=name,bounds=[lo.tolist(),hi.tolist()],views=views)),encoding='utf-8');done.append(name)
    (out/'list.json').write_text(json.dumps(done),encoding='utf-8');print('inputs',done);raise SystemExit

import unreal,math
root=unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_saved_dir())+'MatLook/'
names=json.load(open(root+'list.json'))
tools=unreal.AssetToolsHelpers.get_asset_tools();sub=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
unreal.EditorLevelLibrary.new_level('/Game/MatLook/L_MatLook');world=unreal.EditorLevelLibrary.get_editor_world()
parent=unreal.load_asset('/Game/Finishes/M_GeneratedPBR')
def rot(forward,up):
    f=unreal.Vector(*forward);u=unreal.Vector(*up);return unreal.MathLibrary.make_rot_from_xz(f,u)
# Lights: key from above the photo side, fill from the left at a grazing angle, sky for ambient and reflections.
for rotation,intensity in ((unreal.Rotator(pitch=-40,yaw=60,roll=0),4.),(unreal.Rotator(pitch=-12,yaw=-60,roll=0),1.5)):
    light=sub.spawn_actor_from_class(unreal.DirectionalLight,unreal.Vector(0,0,500),rotation);light.light_component.set_editor_property('intensity',intensity)
    light.root_component.set_editor_property('mobility',unreal.ComponentMobility.MOVABLE)
sky=sub.spawn_actor_from_class(unreal.SkyLight,unreal.Vector(0,0,400));sky.light_component.set_editor_property('intensity',3.5);sky.light_component.set_editor_property('lower_hemisphere_is_black',False);sky.light_component.set_editor_property('lower_hemisphere_color',unreal.LinearColor(.6,.6,.6,1));sky.root_component.set_editor_property('mobility',unreal.ComponentMobility.MOVABLE)
atmo=sub.spawn_actor_from_class(unreal.SkyAtmosphere,unreal.Vector(0,0,0))
# A light grey floor under everything, as a room floor would bounce light.
floor=sub.spawn_actor_from_object(unreal.load_asset('/Engine/BasicShapes/Plane'),unreal.Vector(0,0,-.5));floor.set_actor_scale3d(unreal.Vector(60,60,1))
grey=tools.create_asset('MI_Floor','/Game/MatLook',unreal.MaterialInstanceConstant,unreal.MaterialInstanceConstantFactoryNew());grey.set_editor_property('parent',unreal.load_asset('/Engine/BasicShapes/BasicShapeMaterial'))
floor.static_mesh_component.set_material(0,grey)
placed=[]
for name in names:
    d=root+name+'/';info=json.load(open(d+'views.json'))
    tasks=[]
    for fn in ('model.obj','base_color.png','normal.png','roughness.png','metallic.png'):
        t=unreal.AssetImportTask();t.set_editor_property('filename',d+fn);t.set_editor_property('destination_path','/Game/MatLook/'+name);t.set_editor_property('automated',True);t.set_editor_property('replace_existing',True);t.set_editor_property('save',False);tasks.append(t)
    tools.import_asset_tasks(tasks)
    assets=unreal.EditorAssetLibrary.list_assets('/Game/MatLook/'+name,recursive=True)
    unreal.log('YOHAKU_MATLOOK assets '+name+' '+str(list(assets)))
    load=lambda stem:next((unreal.load_asset(a) for a in assets if a.split('/')[-1].split('.')[0]==stem),None)
    mesh=next((unreal.load_asset(a) for a in assets if isinstance(unreal.load_asset(a),unreal.StaticMesh)),None)
    # Imported meshes get Nanite, which scene captures draw from a coarse fallback: the app's mesh has none.
    ns=mesh.get_editor_property('nanite_settings');ns.set_editor_property('enabled',False);mesh.set_editor_property('nanite_settings',ns)
    tex={k:load(k) for k in ('base_color','normal','roughness','metallic')}
    for k in tex:tex[k].set_editor_property('never_stream',True)
    for k in ('normal','roughness','metallic'):
        tex[k].set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP);tex[k].set_editor_property('srgb',False)
    mic=tools.create_asset('MI_'+name,'/Game/MatLook/'+name,unreal.MaterialInstanceConstant,unreal.MaterialInstanceConstantFactoryNew());mic.set_editor_property('parent',parent)
    for p,k in (('BaseColorTexture','base_color'),('NormalTexture','normal'),('RoughnessTexture','roughness'),('MetallicTexture','metallic')):unreal.MaterialEditingLibrary.set_material_instance_texture_parameter_value(mic,p,tex[k])
    unreal.MaterialEditingLibrary.update_material_instance(mic)
    a=sub.spawn_actor_from_object(mesh,unreal.Vector(0,0,0));a.static_mesh_component.set_material(0,mic)
    b=a.get_actor_bounds(False);unreal.log('YOHAKU_MATLOOK bounds '+name+' '+str(b)+' expected '+str(info['bounds']))
    placed.append((name,a,info))
sky.light_component.recapture_sky()
for name,a,info in placed:
    for other,b,_ in placed:b.set_actor_hidden_in_game(other!=name);b.set_is_temporarily_hidden_in_editor(other!=name)
    for view in info['views']:
        rt=unreal.RenderingLibrary.create_render_target2d(world,view['size'],view['size'],unreal.TextureRenderTargetFormat.RTF_RGBA8)
        cap=sub.spawn_actor_from_class(unreal.SceneCapture2D,unreal.Vector(*view['eye']),rot(view['forward'],view['up']))
        c=cap.capture_component2d;c.set_editor_property('texture_target',rt);c.set_editor_property('capture_source',unreal.SceneCaptureSource.SCS_FINAL_COLOR_LDR);c.set_editor_property('fov_angle',view['fov'])

        pp=c.get_editor_property('post_process_settings');pp.set_editor_property('override_auto_exposure_method',True);pp.set_editor_property('auto_exposure_method',unreal.AutoExposureMethod.AEM_MANUAL)
        pp.set_editor_property('override_auto_exposure_bias',True);pp.set_editor_property('auto_exposure_bias',1.8);c.set_editor_property('post_process_settings',pp)
        unreal.AutomationLibrary.finish_loading_before_screenshot()
        for _ in range(4):c.capture_scene()
        unreal.RenderingLibrary.export_render_target(world,rt,root+name+'/','view-'+view['name']+'.png');cap.destroy_actor()
unreal.log('YOHAKU_MATLOOK_DONE '+root)
unreal.SystemLibrary.quit_editor()
