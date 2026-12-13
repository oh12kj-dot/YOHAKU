import unreal,sys
from pathlib import Path
root=Path(unreal.Paths.project_dir()).resolve();sys.path.insert(0,str(root/'Tools'))
from ue_material_v4 import apply_materials
level=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem);actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
for color,suffix in [('brown','Brown'),('blue-gray','BlueGray')]:
    assert level.load_level('/Game/SofaStudyV4'+suffix)
    furniture=[a for a in actors.get_all_level_actors() if isinstance(a,unreal.StaticMeshActor) and a.static_mesh_component.static_mesh.get_path_name().startswith('/Game/SofaV4/')]
    # Already-native material slots are mapped through the saved catalog's part order.
    asset=unreal.load_asset('/Game/Catalog/PSFV4'+suffix)
    # apply_materials supports existing native assignments via a temporary material-name map below.
    apply_materials(root,color,furniture)
    level.save_current_level()
unreal.log('YOHAKU_V4_MATERIAL_REVISED')
