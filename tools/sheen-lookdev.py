import sys
if '--inputs' in sys.argv:
    from pathlib import Path
    from PIL import Image
    out=Path(__file__).resolve().parents[1]/'apps/ue/Saved/Lookdev';out.mkdir(parents=True,exist_ok=True)
    for name,rgb in {'base':(41,51,82),'normal':(128,128,255),'rough':(224,224,224),'plain':(0,0,0),'sheen':(0,255,0)}.items():Image.new('RGB',(64,64),rgb).save(out/(name+'.png'))
    raise SystemExit
"""Look-development capture for the generated product master (study aid, not shipped).

Run inside the editor (rendering enabled):
  UnrealEditor.exe Yohaku.uproject -ExecutePythonScript=tools/sheen-lookdev.py -RenderOffscreen -unattended
Writes Saved/Lookdev/lookdev-capture.png: spheres with the same flat fabric colour and roughness, the metallic map's G
channel 0 (left, previous look) and 1 (right, cloth sheen), under one directional light and sky light.
"""
import os,unreal
# Input PNGs are written beforehand by `python tools/sheen-lookdev.py --inputs` (editor Python has no numpy).
root=unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_saved_dir())+'Lookdev/'
files={k:root+k+'.png' for k in ('base','normal','rough','plain','sheen')}
tasks=[]
for key,path in files.items():
    t=unreal.AssetImportTask();t.set_editor_property('filename',path);t.set_editor_property('destination_path','/Game/Lookdev');t.set_editor_property('automated',True);t.set_editor_property('replace_existing',True);tasks.append(t)
unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)
unreal.EditorLevelLibrary.new_level('/Game/Lookdev/L_Lookdev')
tex={k:unreal.load_asset('/Game/Lookdev/'+os.path.splitext(os.path.basename(p))[0]) for k,p in files.items()}
# The app creates these as plain linear RGBA textures at runtime; avoid name-based normal-map (BC5) compression.
for k in ('normal','rough','plain','sheen'):
    tex[k].set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP);tex[k].set_editor_property('srgb',False)
parent=unreal.load_asset('/Game/Finishes/M_GeneratedPBR');lib=unreal.MaterialEditingLibrary
tools=unreal.AssetToolsHelpers.get_asset_tools()
actors=unreal.EditorActorSubsystem() if hasattr(unreal,'EditorActorSubsystem') else None
sub=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
sphere=unreal.load_asset('/Engine/BasicShapes/Sphere');world=unreal.EditorLevelLibrary.get_editor_world()
for i,surface in enumerate(('plain','sheen')):
    mic=tools.create_asset('MI_Lookdev_'+surface,'/Game/Lookdev',unreal.MaterialInstanceConstant,unreal.MaterialInstanceConstantFactoryNew())
    mic.set_editor_property('parent',parent)
    for name,key in (('BaseColorTexture','base'),('NormalTexture','normal'),('RoughnessTexture','rough'),('MetallicTexture',surface)):
        unreal.MaterialEditingLibrary.set_material_instance_texture_parameter_value(mic,name,tex[key])
    unreal.MaterialEditingLibrary.update_material_instance(mic)
    a=sub.spawn_actor_from_object(sphere,unreal.Vector(0,(i-.5)*130,100));a.static_mesh_component.set_material(0,mic)
ref=sub.spawn_actor_from_object(sphere,unreal.Vector(0,-195,100))   # engine default material: lighting sanity check
ref.static_mesh_component.set_material(0,unreal.load_asset('/Engine/BasicShapes/BasicShapeMaterial'))
# Key light from the camera side, fill from the left at a grazing angle.
for rotation,intensity in ((unreal.Rotator(pitch=-35,yaw=25,roll=0),4.),(unreal.Rotator(pitch=-10,yaw=-80,roll=0),2.)):
    light=sub.spawn_actor_from_class(unreal.DirectionalLight,unreal.Vector(0,0,400),rotation)
    light.light_component.set_editor_property('intensity',intensity)
    light.root_component.set_editor_property('mobility',unreal.ComponentMobility.MOVABLE)   # unbuilt level: static lights do nothing
sky=sub.spawn_actor_from_class(unreal.SkyLight,unreal.Vector(0,0,300));sky.light_component.set_editor_property('intensity',1.)
sky.root_component.set_editor_property('mobility',unreal.ComponentMobility.MOVABLE)
rt=unreal.RenderingLibrary.create_render_target2d(world,1200,600,unreal.TextureRenderTargetFormat.RTF_RGBA8)
cap=sub.spawn_actor_from_class(unreal.SceneCapture2D,unreal.Vector(-320,0,100),unreal.Rotator(0,0,0))
c=cap.capture_component2d;c.set_editor_property('texture_target',rt);c.set_editor_property('capture_source',unreal.SceneCaptureSource.SCS_FINAL_COLOR_LDR)
c.set_editor_property('fov_angle',60.)
pp=c.get_editor_property('post_process_settings')
pp.set_editor_property('override_auto_exposure_method',True);pp.set_editor_property('auto_exposure_method',unreal.AutoExposureMethod.AEM_MANUAL)
pp.set_editor_property('override_auto_exposure_bias',True);pp.set_editor_property('auto_exposure_bias',2.)
c.set_editor_property('post_process_settings',pp)
unreal.AutomationLibrary.finish_loading_before_screenshot()   # flush shader compilation and streaming
for _ in range(3):c.capture_scene()
unreal.RenderingLibrary.export_render_target(world,rt,root,'lookdev-capture.png')
unreal.log('YOHAKU_LOOKDEV_DONE '+root)
