"""Door and light finishes: white painted wood, matte silver hardware, lit ceiling diffuser. Editor-only."""
import unreal

tools = unreal.AssetToolsHelpers.get_asset_tools()
lib = unreal.MaterialEditingLibrary


def material(name):
    path = "/Game/Finishes/" + name
    mat = unreal.load_asset(path) if unreal.EditorAssetLibrary.does_asset_exist(path) else \
        tools.create_asset(name, "/Game/Finishes", unreal.Material, unreal.MaterialFactoryNew())
    lib.delete_all_material_expressions(mat)
    return mat


def constant(mat, value, prop, y):
    node = lib.create_material_expression(mat, unreal.MaterialExpressionConstant, -250, y)
    node.set_editor_property("r", value)
    assert lib.connect_material_property(node, "", prop)


def save(mat):
    lib.recompile_material(mat)
    assert unreal.EditorAssetLibrary.save_loaded_asset(mat)


# White painted wood: a warm white with faint vertical grain that shows through the paint.
# World position keeps the grain the same size on every door; both horizontal axes are used so the
# streaks stay vertical on walls of any direction.
white = material("M_WhiteWood")
world = lib.create_material_expression(white, unreal.MaterialExpressionWorldPosition, -800, -100)
grain = lib.create_material_expression(white, unreal.MaterialExpressionCustom, -400, -100)
position = unreal.CustomInput()
position.set_editor_property("input_name", "Position")
grain.set_editor_property("inputs", [position])
grain.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
grain.set_editor_property("code", """
float a=sin(Position.x*2.3+sin(Position.z*0.06)*2.5+sin(Position.x*0.31)*1.7);
float b=sin(Position.y*2.3+sin(Position.z*0.05)*2.5+sin(Position.y*0.29)*1.7);
float g=(a+b)*0.5;
return float3(0.80,0.785,0.75)*(0.975+0.025*g);
""")
assert lib.connect_material_expressions(world, "", grain, "Position")
assert lib.connect_material_property(grain, "", unreal.MaterialProperty.MP_BASE_COLOR)
constant(white, .55, unreal.MaterialProperty.MP_ROUGHNESS, 180)
save(white)

# Matte (brushed) silver: metallic with fairly high roughness so it reads satin, not mirror.
silver = material("M_MatteSilver")
color = lib.create_material_expression(silver, unreal.MaterialExpressionConstant3Vector, -500, 0)
color.set_editor_property("constant", unreal.LinearColor(.62, .63, .64, 1))
assert lib.connect_material_property(color, "", unreal.MaterialProperty.MP_BASE_COLOR)
constant(silver, 1.0, unreal.MaterialProperty.MP_METALLIC, 120)
constant(silver, .42, unreal.MaterialProperty.MP_ROUGHNESS, 240)
save(silver)

# Ceiling light diffuser while lit: soft white that glows (emissive), so the fixture reads as the light source.
diffuser = material("M_LightDiffuser")
base = lib.create_material_expression(diffuser, unreal.MaterialExpressionConstant3Vector, -500, 0)
base.set_editor_property("constant", unreal.LinearColor(.9, .9, .88, 1))
assert lib.connect_material_property(base, "", unreal.MaterialProperty.MP_BASE_COLOR)
glow = lib.create_material_expression(diffuser, unreal.MaterialExpressionConstant3Vector, -500, 200)
glow.set_editor_property("constant", unreal.LinearColor(40, 39, 36, 1))
assert lib.connect_material_property(glow, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
constant(diffuser, .6, unreal.MaterialProperty.MP_ROUGHNESS, 400)
save(diffuser)
print("YOHAKU door materials ready")
