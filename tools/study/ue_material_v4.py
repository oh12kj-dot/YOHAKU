"""New UE-only photo-guided upholstery. No v3 images or materials; inferred PBR, not a scan."""
import unreal
lib=unreal.MaterialEditingLibrary
tools=unreal.AssetToolsHelpers.get_asset_tools()
ROOT='/Game/UEFabricV4'

def constant(mat,v,prop):
    node=lib.create_material_expression(mat,unreal.MaterialExpressionConstant)
    node.set_editor_property('r',v);assert lib.connect_material_property(node,'',prop)

def simple(name,rgb,rough,metal=0):
    mat=unreal.load_asset(ROOT+'/'+name) or tools.create_asset(name,ROOT,unreal.Material,unreal.MaterialFactoryNew())
    lib.delete_all_material_expressions(mat)
    c=lib.create_material_expression(mat,unreal.MaterialExpressionConstant3Vector)
    c.set_editor_property('constant',unreal.LinearColor(*rgb,1));lib.connect_material_property(c,'',unreal.MaterialProperty.MP_BASE_COLOR)
    constant(mat,rough,unreal.MaterialProperty.MP_ROUGHNESS);constant(mat,metal,unreal.MaterialProperty.MP_METALLIC)
    constant(mat,.32,unreal.MaterialProperty.MP_SPECULAR)
    return mat

def custom(mat,uv,texture,code,output):
    obj=lib.create_material_expression(mat,unreal.MaterialExpressionTextureObject)
    obj.set_editor_property('texture',texture)
    n=lib.create_material_expression(mat,unreal.MaterialExpressionCustom)
    inputs=[]
    for label in ['UV','Tex']:
        i=unreal.CustomInput();i.set_editor_property('input_name',label);inputs.append(i)
    n.set_editor_property('inputs',inputs);n.set_editor_property('code',code);n.set_editor_property('output_type',output)
    assert lib.connect_material_expressions(uv,'',n,'UV');assert lib.connect_material_expressions(obj,'',n,'Tex');return n

def apply_materials(root,color,actors):
    suffix='Brown' if color=='brown' else 'BlueGray'
    rgb=[.17,.061,.023] if color=='brown' else [.045,.067,.085]
    mat=simple('M_PSF_'+suffix,rgb,.68)
    source=root.parent.parent/'experiments/ue5-sofa/material-source-v4'/(color+'-basecolor-v1.png')
    task=unreal.AssetImportTask();task.set_editor_property('filename',str(source));task.set_editor_property('destination_path',ROOT+'/Textures/'+suffix)
    task.set_editor_property('automated',True);task.set_editor_property('replace_existing',True);task.set_editor_property('save',True)
    tools.import_asset_tasks([task]);texture=unreal.load_asset(task.get_editor_property('imported_object_paths')[0]);assert texture
    texture.set_editor_property('srgb',True);texture.set_editor_property('power_of_two_mode',unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
    texture.set_editor_property('address_x',unreal.TextureAddress.TA_WRAP);texture.set_editor_property('address_y',unreal.TextureAddress.TA_WRAP)
    unreal.EditorAssetLibrary.save_loaded_asset(texture)
    uv=lib.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate)
    sample=lib.create_material_expression(mat,unreal.MaterialExpressionTextureSample)
    sample.set_editor_property('texture',texture);sample.set_editor_property('sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    lib.connect_material_expressions(uv,'',sample,'UVs')
    gain=lib.create_material_expression(mat,unreal.MaterialExpressionMultiply);gain.set_editor_property('const_b',.72 if color=='brown' else .62)
    lib.connect_material_expressions(sample,'RGB',gain,'A');lib.connect_material_property(gain,'',unreal.MaterialProperty.MP_BASE_COLOR)
    rough=custom(mat,uv,texture,'float l=dot(Texture2DSample(Tex,TexSampler,UV).rgb,float3(.2126,.7152,.0722));return clamp(.72-l*.28,.57,.76);',unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    lib.connect_material_property(rough,'',unreal.MaterialProperty.MP_ROUGHNESS)
    normal=custom(mat,uv,texture,'float e=1.0/2048.0;float3 w=float3(.2126,.7152,.0722);float x=dot(Texture2DSample(Tex,TexSampler,UV+float2(e,0)).rgb-Texture2DSample(Tex,TexSampler,UV-float2(e,0)).rgb,w);float y=dot(Texture2DSample(Tex,TexSampler,UV+float2(0,e)).rgb-Texture2DSample(Tex,TexSampler,UV-float2(0,e)).rgb,w);return normalize(float3(-x*3,-y*3,1));',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    lib.connect_material_property(normal,'',unreal.MaterialProperty.MP_NORMAL)
    mats={'Upholstery':mat,'Stitch':simple('M_Stitch_'+suffix,[v*.60 for v in rgb],.82),
        'Leg':simple('M_Powdercoat',[.008,.009,.01],.43,.35),'PowerPlate':simple('M_PowerPanel',[.011,.013,.015],.67),
        'Socket':simple('M_Socket',[.019,.021,.024],.76),'USB':simple('M_USB',[.32,.34,.36],.3,.85),
        'Rubber':simple('M_Rubber',[.004,.005,.006],.95),'Cavity':simple('M_Cavity',[.001,.002,.003],.92)}
    assigned=[]
    for a in actors:
        c=a.static_mesh_component
        for index,slot in enumerate(c.static_mesh.get_editor_property('static_materials')):
            name=slot.get_editor_property('material_interface').get_name()
            key=next((k for k in mats if 'UE_SLOT_'+k in name),None)
            if not key:
                key='Upholstery' if 'M_PSF_' in name else 'Stitch' if 'M_Stitch_' in name else 'Leg' if 'Powdercoat' in name else 'PowerPlate' if 'PowerPanel' in name else 'Socket' if 'Socket' in name else 'USB' if 'USB' in name else 'Rubber' if 'Rubber' in name else 'Cavity' if 'Cavity' in name else None
            assert key,name
            label=a.get_actor_label()
            if 'power-panel' in label:key='PowerPlate'
            elif 'rubber-foot' in label:key='Rubber'
            elif 'socket-slot' in label or 'usb-port' in label:key='Cavity'
            c.set_material(index,mats[key]);c.static_mesh.set_material(index,mats[key]);unreal.EditorAssetLibrary.save_loaded_asset(c.static_mesh)
            assigned.append({'actor':label,'material':mats[key].get_path_name()})
    for m in mats.values():
        m.set_editor_property('used_with_nanite',True);lib.recompile_material(m);unreal.EditorAssetLibrary.save_loaded_asset(m)
    return {'new_materials':True,'reused_textures':False,'recipe':'new reference-guided built-in ImageGen albedo, native local-detail tangent normal and variable roughness','assignments':assigned,'validation':'photo-estimated; no measured PBR'}
