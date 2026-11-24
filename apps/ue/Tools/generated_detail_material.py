"""Separate detailed master; legacy generated materials remain intact."""
import unreal
lib=unreal.MaterialEditingLibrary
path='/Game/Finishes/M_GeneratedPBR_Detail'
mat=unreal.load_asset(path) or unreal.AssetToolsHelpers.get_asset_tools().create_asset('M_GeneratedPBR_Detail','/Game/Finishes',unreal.Material,unreal.MaterialFactoryNew())
lib.delete_all_material_expressions(mat);mat.set_editor_property('two_sided',True)
def scalar(name,value):
 n=lib.create_material_expression(mat,unreal.MaterialExpressionScalarParameter);n.set_editor_property('parameter_name',name);n.set_editor_property('default_value',value);return n
def tex(name,default,uv=None,color=False):
 n=lib.create_material_expression(mat,unreal.MaterialExpressionTextureSampleParameter2D)
 n.set_editor_property('parameter_name',name);n.set_editor_property('texture',unreal.load_asset('/Game/Finishes/Defaults/T_Generated'+default))
 n.set_editor_property('sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_COLOR if color else unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
 if uv:assert lib.connect_material_expressions(uv,'',n,'UVs')
 return n
def custom(code,nodes,output):
 n=lib.create_material_expression(mat,unreal.MaterialExpressionCustom);inputs=[]
 for name in nodes:
  i=unreal.CustomInput();i.set_editor_property('input_name',name);inputs.append(i)
 n.set_editor_property('inputs',inputs);n.set_editor_property('code',code);n.set_editor_property('output_type',output)
 for name,(node,pin) in nodes.items():assert lib.connect_material_expressions(node,pin,n,name)
 return n
uv=lib.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate)
tiling=scalar('DetailTiling',24);duv=lib.create_material_expression(mat,unreal.MaterialExpressionMultiply)
assert lib.connect_material_expressions(uv,'',duv,'A');assert lib.connect_material_expressions(tiling,'',duv,'B')
base=tex('BaseColorTexture','BaseColor',color=True);normal=tex('NormalTexture','Normal');rough=tex('RoughnessTexture','Roughness');metal=tex('MetallicTexture','Metallic')
detail=tex('DetailNormalTexture','Normal',duv);dr=tex('DetailRoughnessTexture','Roughness',duv);mask=tex('DetailMaskTexture','Metallic')
ns=scalar('DetailNormalStrength',1);rs=scalar('DetailRoughnessStrength',1)
blend=custom('float3 n=N*2-1; float3 d=D*2-1; float w=saturate(M*S); return normalize(float3(n.xy+d.xy*w,n.z*lerp(1,d.z,w)));',{'N':(normal,'RGB'),'D':(detail,'RGB'),'M':(mask,'R'),'S':(ns,'')},unreal.CustomMaterialOutputType.CMOT_FLOAT3)
r=custom('return lerp(R,D,saturate(M*S));',{'R':(rough,'R'),'D':(dr,'R'),'M':(mask,'R'),'S':(rs,'')},unreal.CustomMaterialOutputType.CMOT_FLOAT1)
for node,pin,prop in [(base,'RGB',unreal.MaterialProperty.MP_BASE_COLOR),(blend,'',unreal.MaterialProperty.MP_NORMAL),(r,'',unreal.MaterialProperty.MP_ROUGHNESS),(metal,'R',unreal.MaterialProperty.MP_METALLIC)]:assert lib.connect_material_property(node,pin,prop)
lib.recompile_material(mat);assert unreal.EditorAssetLibrary.save_loaded_asset(mat)
unreal.log('YOHAKU_DETAIL_MATERIAL_READY')
