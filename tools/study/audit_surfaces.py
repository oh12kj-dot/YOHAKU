"""Read back cooked-source surface coordinates without rendering or changing assets."""
from pathlib import Path
import json,unreal
root=Path(unreal.Paths.project_dir()).resolve()
records=[]
for suffix in ('Brown','BlueGray'):
    asset=unreal.load_asset('/Game/Catalog/PSF'+suffix)
    vertices=asset.get_editor_property('surface_vertices_mm')
    triangles=asset.get_editor_property('surface_triangles')
    assert vertices and triangles
    low=[min(getattr(v,a) for v in vertices) for a in ('x','y','z')]
    high=[max(getattr(v,a) for v in vertices) for a in ('x','y','z')]
    records.append({'asset':str(asset.get_path_name()),'vertices':len(vertices),'triangles':len(triangles)//3,
                    'minMm':low,'maxMm':high,'sizeMm':[b-a for a,b in zip(low,high)]})
(root/'Saved/surface-audit.json').write_text(json.dumps(records,indent=2),encoding='utf-8')
unreal.log('YOHAKU_SURFACE_AUDIT_READY')
