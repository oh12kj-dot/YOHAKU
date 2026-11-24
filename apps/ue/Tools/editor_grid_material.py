import unreal
lib=unreal.MaterialEditingLibrary;tools=unreal.AssetToolsHelpers.get_asset_tools()
path='/Game/Finishes/M_EditorGrid';mat=unreal.load_asset(path) or tools.create_asset('M_EditorGrid','/Game/Finishes',unreal.Material,unreal.MaterialFactoryNew())
lib.delete_all_material_expressions(mat)
mat.set_editor_property('blend_mode',unreal.BlendMode.BLEND_TRANSLUCENT);mat.set_editor_property('shading_model',unreal.MaterialShadingModel.MSM_UNLIT);mat.set_editor_property('two_sided',True)
c=lib.create_material_expression(mat,unreal.MaterialExpressionConstant3Vector);c.set_editor_property('constant',unreal.LinearColor(.15,.25,.3,1));lib.connect_material_property(c,'',unreal.MaterialProperty.MP_EMISSIVE_COLOR)
a=lib.create_material_expression(mat,unreal.MaterialExpressionConstant);a.set_editor_property('r',.17);lib.connect_material_property(a,'',unreal.MaterialProperty.MP_OPACITY)
lib.recompile_material(mat);unreal.EditorAssetLibrary.save_loaded_asset(mat)
unreal.log('YOHAKU_FLOOR_GRID_MATERIAL_READY')
