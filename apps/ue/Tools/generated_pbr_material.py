"""Cloth sheen on the generated product master (ADR-037). Keeps the four map parameters.

The metallic map carries metallic in R and the cloth sheen weight in G. Cloth = saturate(G - R), so grey-scale
maps written before ADR-037 (G == R) keep their previous default-lit look exactly. Cloth (CustomData0) is
reachable from Python only as the ClearCoat pin of MakeMaterialAttributes, so the master is converted to material attributes.
"""
import unreal
lib=unreal.MaterialEditingLibrary
mat=unreal.load_asset('/Game/Finishes/M_GeneratedPBR');assert mat,'Generated product master shader missing'
def convert():
    P=unreal.MaterialProperty
    base=lib.get_material_property_input_node(mat,P.MP_BASE_COLOR);normal=lib.get_material_property_input_node(mat,P.MP_NORMAL)
    rough=lib.get_material_property_input_node(mat,P.MP_ROUGHNESS);metal=lib.get_material_property_input_node(mat,P.MP_METALLIC)
    assert base and normal and rough and metal and str(metal.get_editor_property('parameter_name'))=='MetallicTexture'
    def custom(code,inputs,output,y):
        n=lib.create_material_expression(mat,unreal.MaterialExpressionCustom,-260,y);n.set_editor_property('desc','YOHAKU_CLOTH_SHEEN')
        pins=[]
        for name in inputs:
            i=unreal.CustomInput();i.set_editor_property('input_name',name);pins.append(i)
        n.set_editor_property('inputs',pins);n.set_editor_property('code',code);n.set_editor_property('output_type',output)
        for name,(node,pin) in inputs.items():assert lib.connect_material_expressions(node,pin,n,name)
        return n
    cloth=custom('return saturate(G-R);',{'G':(metal,'G'),'R':(metal,'R')},unreal.CustomMaterialOutputType.CMOT_FLOAT1,600)
    fuzz=custom('return saturate(B*1.3+0.08);',{'B':(base,'RGB')},unreal.CustomMaterialOutputType.CMOT_FLOAT3,720)
    make=lib.create_material_expression(mat,unreal.MaterialExpressionMakeMaterialAttributes,0,300)
    # CustomData0 (cloth amount) is exposed as the ClearCoat pin.
    for node,pin,target in [(base,'RGB','BaseColor'),(normal,'','Normal'),(rough,'R','Roughness'),(metal,'R','Metallic'),(fuzz,'','SubsurfaceColor'),(cloth,'','ClearCoat')]:
        assert lib.connect_material_expressions(node,pin,make,target),target
    mat.set_editor_property('use_material_attributes',True)
    assert lib.connect_material_property(make,'',P.MP_MATERIAL_ATTRIBUTES)
    mat.set_editor_property('shading_model',unreal.MaterialShadingModel.MSM_CLOTH)
    lib.recompile_material(mat);assert unreal.EditorAssetLibrary.save_loaded_asset(mat)
    unreal.log('YOHAKU_CLOTH_MATERIAL_READY')
if mat.get_editor_property('use_material_attributes') and mat.get_editor_property('shading_model')==unreal.MaterialShadingModel.MSM_CLOTH:
    unreal.log('YOHAKU_CLOTH_MATERIAL_READY')   # already converted (idempotent)
else:
    convert()
