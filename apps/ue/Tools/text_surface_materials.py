"""Build local-coordinate wood and woven fabric for text-generated furniture."""

import unreal


lib = unreal.MaterialEditingLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()

WOOD = """
float2 P = UV;
float Bend = sin(P.x * .083 + P.y * .041) * 2.4 + sin(P.x * .19 - P.y * .21) * .52;
float Phase = P.y * 4.7 + Bend + sin(P.y * 1.31) * 1.2;
float FinePhase = P.y * 23.0 + Bend * 2.1;
float Visibility = 1.0 - smoothstep(.08, .28, max(length(ddx(P)), length(ddy(P))));
float Ring = pow(.5 + .5 * sin(Phase), 7);
float Grain = sin(FinePhase) * Visibility;
float Drift = sin(P.y * .7 + P.x * .028) * sin(P.y * .37 - P.x * .12);
return float3(1.03 - .18 * Ring + .10 * Drift + .028 * Grain, -.011 * Grain, -.034 * cos(Phase) - .016 * Grain);
"""

FABRIC = """
float2 P = UV * 5.5;
float2 Wave = sin(P * 6.2831853);
float Interlace = sin((P.x + P.y) * 3.14159265);
float Fade = 1.0 - smoothstep(.18, .55, max(length(ddx(P)), length(ddy(P))));
float Yarn = (Wave.x * Wave.x - Wave.y * Wave.y) * Interlace;
float Variation = sin(UV.x * .64) * sin(UV.y * .73 + UV.x * .1);
return float3(.99 + .045 * Variation + .11 * Yarn * Fade, Wave.x * .19 * Fade, Wave.y * .19 * Fade);
"""


def build(name, tint, roughness, pattern):
    path = "/Game/Finishes/" + name
    material = unreal.load_asset(path) if unreal.EditorAssetLibrary.does_asset_exist(path) else tools.create_asset(
        name, "/Game/Finishes", unreal.Material, unreal.MaterialFactoryNew())
    lib.delete_all_material_expressions(material)

    def node(kind, x, y):
        return lib.create_material_expression(material, kind, x, y)

    def custom(code, name, source, output, y):
        expression = node(unreal.MaterialExpressionCustom, -250, y)
        pin = unreal.CustomInput()
        pin.set_editor_property("input_name", name)
        expression.set_editor_property("inputs", [pin])
        expression.set_editor_property("code", code)
        expression.set_editor_property("output_type", output)
        assert lib.connect_material_expressions(source, "", expression, name)
        return expression

    float3 = unreal.CustomMaterialOutputType.CMOT_FLOAT3
    coordinates = node(unreal.MaterialExpressionTextureCoordinate, -820, 40)
    detail = custom(pattern, "UV", coordinates, float3, -80)
    tone = custom("return Detail.x;", "Detail", detail, unreal.CustomMaterialOutputType.CMOT_FLOAT1, -270)
    normal = custom("return normalize(float3(Detail.yz, 1));", "Detail", detail, float3, 140)
    color = node(unreal.MaterialExpressionConstant3Vector, -520, -320)
    color.set_editor_property("constant", unreal.LinearColor(*tint, 1))
    multiply = node(unreal.MaterialExpressionMultiply, 0, -160)
    assert lib.connect_material_expressions(color, "", multiply, "A")
    assert lib.connect_material_expressions(tone, "", multiply, "B")
    assert lib.connect_material_property(multiply, "", unreal.MaterialProperty.MP_BASE_COLOR)
    assert lib.connect_material_property(normal, "", unreal.MaterialProperty.MP_NORMAL)
    rough = node(unreal.MaterialExpressionConstant, 0, 280)
    rough.set_editor_property("r", roughness)
    assert lib.connect_material_property(rough, "", unreal.MaterialProperty.MP_ROUGHNESS)
    lib.recompile_material(material)
    assert unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False)


build("M_TextWood", (.19, .107, .057), .54, WOOD)
build("M_TextFabric", (.30, .40, .31), .83, FABRIC)
unreal.log("YOHAKU_TEXT_SURFACE_MATERIALS_READY")
