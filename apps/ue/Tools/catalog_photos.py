"""UI photographs, kept separate from every model material."""
from pathlib import Path
import hashlib,json
import unreal

def prepare():
    root=Path(unreal.Paths.project_dir()).resolve()/'Tools/catalog-photos'
    for record in json.loads((root/'source.json').read_text(encoding='utf-8')):
        source=root/(record['name']+'.jpg')
        assert hashlib.sha256(source.read_bytes()).hexdigest()==record['sha256']
        target='/Game/Catalog/Thumbnails/'+record['name']
        if not unreal.EditorAssetLibrary.does_asset_exist(target):
            task=unreal.AssetImportTask()
            for key,value in {'filename':str(source),'destination_path':'/Game/Catalog/Thumbnails',
                              'destination_name':record['name'],'automated':True,'save':True}.items():
                task.set_editor_property(key,value)
            unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture=unreal.load_asset(target)
        assert texture
        texture.set_editor_property('max_texture_size',512)
        texture.set_editor_property('srgb',True)
        assert unreal.EditorAssetLibrary.save_loaded_asset(texture)
    unreal.log('YOHAKU_CATALOG_PHOTOS_READY')

if __name__=='__main__':prepare()
