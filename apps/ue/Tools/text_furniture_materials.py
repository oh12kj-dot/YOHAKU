"""Create only the two dedicated materials used by text-generated televisions."""
import unreal

tools = unreal.AssetToolsHelpers.get_asset_tools()
lib = unreal.MaterialEditingLibrary
for name, rgb, roughness, specular in [
    ("TVScreen", (0.001, 0.001, 0.001), 0.24, 0.18),
    ("TVBody", (0.006, 0.006, 0.006), 0.55, 0.15),
]:
    path = "/Game/Finishes/M_" + name
    mat = unreal.load_asset(path) if unreal.EditorAssetLibrary.does_asset_exist(path) else tools.create_asset(
        "M_" + name, "/Game/Finishes", unreal.Material, unreal.MaterialFactoryNew())
    lib.delete_all_material_expressions(mat)
    color = lib.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector, -300, 0)
    color.set_editor_property("constant", unreal.LinearColor(*rgb, 1))
    assert lib.connect_material_property(color, "", unreal.MaterialProperty.MP_BASE_COLOR)
    for prop, value, y in [(unreal.MaterialProperty.MP_ROUGHNESS, roughness, 160),
                           (unreal.MaterialProperty.MP_SPECULAR, specular, 260)]:
        scalar = lib.create_material_expression(mat, unreal.MaterialExpressionConstant, -300, y)
        scalar.set_editor_property("r", value)
        assert lib.connect_material_property(scalar, "", prop)
    lib.recompile_material(mat)
    assert unreal.EditorAssetLibrary.save_loaded_asset(mat)
unreal.log("YOHAKU_TEXT_TV_BLACK_MATERIALS_READY")
