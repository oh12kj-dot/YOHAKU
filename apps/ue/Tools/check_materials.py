"""Read-only catalog/material audit, run in the native editor commandlet."""
import json
from pathlib import Path
import unreal

root = Path(unreal.Paths.project_dir()).resolve()
source = json.loads((root / "Tools/catalog-source.json").read_text(encoding="utf-8"))
materials = {}
meshes = {}
for entry in source["catalog"]:
    for part in entry["parts"]:
        mesh = unreal.load_asset(part["mesh"])
        material = unreal.load_asset(part["material"])
        assert mesh and material
        materials[part["material"]] = {
            "usedWithNanite": material.get_editor_property("used_with_nanite"),
            "automaticUsage": material.get_editor_property("automatically_set_usage_in_editor"),
        }
        meshes[part["mesh"]] = {
            "naniteEnabled": mesh.get_editor_property("nanite_settings").get_editor_property("enabled"),
            "materialMatches": mesh.get_material(0) == material,
        }
output = {"materials": materials, "meshes": meshes,
          "allNaniteMaterialsReady": all(m["usedWithNanite"] for m in materials.values()),
          "allAssignmentsMatch": all(m["materialMatches"] for m in meshes.values())}
(root / "Saved/material-audit.json").write_text(json.dumps(output, indent=2), encoding="utf-8")
unreal.log("YOHAKU_MATERIAL_AUDIT_COMPLETE")
assert output["allNaniteMaterialsReady"], "Furniture material lacks persisted Nanite usage"
assert output["allAssignmentsMatch"], "Furniture material assignment differs from catalog"
generated = unreal.load_asset('/Game/Finishes/M_GeneratedPBR')
assert generated, 'Generated product master shader missing'
assert {str(n) for n in unreal.MaterialEditingLibrary.get_texture_parameter_names(generated)} == {
    'BaseColorTexture', 'NormalTexture', 'RoughnessTexture', 'MetallicTexture'
}, 'Generated product maps are not independently bound'
# ADR-037: cloth sheen from the metallic map's G channel, all maps routed through material attributes.
assert generated.get_editor_property('shading_model') == unreal.MaterialShadingModel.MSM_CLOTH, 'Generated master lacks cloth sheen'
assert generated.get_editor_property('use_material_attributes'), 'Generated master is not attribute based'
assert unreal.MaterialEditingLibrary.get_material_property_input_node(generated, unreal.MaterialProperty.MP_MATERIAL_ATTRIBUTES), 'Generated attributes unbound'

# v4 remains a separate catalog revision; inspect its own new materials and surface geometry.
for color in ['brown','blue-gray']:
    source_v4=json.loads((root/('Tools/catalog-v4-'+color+'.json')).read_text(encoding='utf-8'))
    asset=unreal.load_asset(source_v4['asset']);assert asset
    assert asset.get_editor_property('asset_version_id')=='study-psf-v4-'+color
    assert len(asset.get_editor_property('parts'))==len(source_v4['parts'])>=36
    for part in source_v4['parts']:
        mesh=unreal.load_asset(part['mesh']);material=unreal.load_asset(part['material'])
        assert mesh and material and '/Game/UEFabricV4/' in part['material']
        assert material.get_editor_property('used_with_nanite')
        assert mesh.get_material(0)==material
    assert asset.prepare_surface_geometry(), 'v4 surface geometry missing'
unreal.log('YOHAKU_V4_MATERIAL_AUDIT_COMPLETE')

assert unreal.load_asset('/Game/Finishes/M_EditorGrid'), 'Build floor grid missing'
detail=unreal.load_asset('/Game/Finishes/M_GeneratedPBR_Detail');assert detail, 'Detailed generated master missing'
assert set(map(str,unreal.MaterialEditingLibrary.get_texture_parameter_names(detail)))=={'BaseColorTexture','NormalTexture','RoughnessTexture','MetallicTexture','DetailNormalTexture','DetailRoughnessTexture','DetailMaskTexture'}
assert set(map(str,unreal.MaterialEditingLibrary.get_scalar_parameter_names(detail)))=={'DetailTiling','DetailNormalStrength','DetailRoughnessStrength'}
