"""Import and verify the user's snow set for the single existing Street map."""
from pathlib import Path
import hashlib, json, os, sys
import unreal

sys.dont_write_bytecode=True
PROJECT=Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir()))
BASE='/Game/Pereulki/StreetSnow/Kit4K'
TEX=BASE+'/Textures'
SOURCE=PROJECT/'Transfer/Snow4K'
MANIFEST=json.loads((SOURCE/'Manifest.json').read_text(encoding='utf-8'))
CONFIG=MANIFEST['textures']
ASSETS=unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
TOOLS=unreal.AssetToolsHelpers.get_asset_tools()
EDITOR=unreal.MaterialEditingLibrary
STAMP='PereulkiSnow4KSource'
FORMATS={
    'BaseColor':('BC7','COLOR'), 'NormalDX':('NORMALMAP','NORMAL'),
    'ORM':('MASKS','MASKS'), 'Height16':('GRAYSCALE','LINEAR_GRAYSCALE'),
    'Mask16':('GRAYSCALE','LINEAR_GRAYSCALE'), 'SnowDepth':('GRAYSCALE','LINEAR_GRAYSCALE'),
    'Wear':('BC7','LINEAR_COLOR'), 'StreetField':('VECTOR_DISPLACEMENTMAP','LINEAR_COLOR')
}

def path_for(key):return TEX+'/'+CONFIG[key]['asset']
def profile(key):return CONFIG[key]['profile']
def sampler(key):return getattr(unreal.MaterialSamplerType,'SAMPLERTYPE_'+FORMATS[profile(key)][1])
def save(obj):
    if not ASSETS.save_loaded_asset(obj,False): raise RuntimeError('Could not write '+obj.get_path_name())
def write_report(name,data):
    target=PROJECT/'Saved/Snow4K'
    target.mkdir(parents=True,exist_ok=True)
    (target/name).write_text(json.dumps(data,indent=2,ensure_ascii=False)+'\n',encoding='utf-8')
def settings(key):
    k=profile(key)
    field=k=='StreetField'
    return {
        'compression_settings':getattr(unreal.TextureCompressionSettings,'TC_'+FORMATS[k][0]),
        'srgb':k=='BaseColor',
        'virtual_texture_streaming':False,
        'flip_green_channel':False,
        'lod_group':(unreal.TextureGroup.TEXTUREGROUP_WORLD_NORMAL_MAP if k=='NormalDX'
                     else unreal.TextureGroup.TEXTUREGROUP_WORLD),
        'max_texture_size':CONFIG[key]['max_size'],
        'lod_bias':0,
        'never_stream':field,
        'address_x':unreal.TextureAddress.TA_CLAMP if field else unreal.TextureAddress.TA_WRAP,
        'address_y':unreal.TextureAddress.TA_CLAMP if field or k=='Mask16' else unreal.TextureAddress.TA_WRAP,
        'mip_gen_settings':(unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS if field else
                            unreal.TextureMipGenSettings.TMGS_SHARPEN0 if k=='BaseColor' else
                            unreal.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE)}
def get(key,create=False):
    cfg=CONFIG[key]
    file=SOURCE/cfg['file']
    path=path_for(key)
    obj=ASSETS.load_asset(path) if ASSETS.does_asset_exist(path) else None
    prior=ASSETS.get_metadata_tag(obj,STAMP) if obj else ''
    if create:
        if hashlib.sha256(file.read_bytes()).hexdigest()!=cfg['sha256']:raise ValueError('Digest error '+str(file))
        if obj and not prior:raise ValueError('Unrelated existing asset at '+path)
        updated=not obj or prior!=cfg['sha256']
        if updated:
            task=unreal.AssetImportTask()
            for field,value in {'filename':str(file),'destination_path':TEX,'destination_name':cfg['asset'],
                                'automated':True,'replace_existing':bool(obj),'save':False}.items():
                task.set_editor_property(field,value)
            TOOLS.import_asset_tasks([task])
            obj=next((x for x in task.get_objects() if isinstance(x,unreal.Texture2D)),None)
        if not obj or obj.get_path_name().split('.')[0]!=path:raise RuntimeError('Bad asset import '+path)
        for field,value in settings(key).items():
            if obj.get_editor_property(field)!=value:
                obj.set_editor_property(field,value)
                updated=True
        if updated:
            ASSETS.set_metadata_tag(obj,STAMP,cfg['sha256'])
            ASSETS.set_metadata_tag(obj,'PereulkiSnow4KRole',profile(key))
            save(obj)
    if not obj or ASSETS.get_metadata_tag(obj,STAMP)!=cfg['sha256']:
        raise RuntimeError('Missing source or wrong hash for '+path)
    dims=[obj.blueprint_get_size_x(),obj.blueprint_get_size_y()]
    if dims!=cfg['original_size']:raise RuntimeError(f'Unexpected dimensions {dims} for {key}')
    for name,val in settings(key).items():
        actual=obj.get_editor_property(name)
        if actual!=val:raise ValueError(f'{path} {name}={actual}, expected {val}')
    return obj

def all_textures(create=False):
    if len(CONFIG)!=17 or len(MANIFEST['source'])!=20:raise RuntimeError('Incomplete kit')
    if create:ASSETS.make_directory(TEX)
    result={}
    for key in CONFIG:
        result[key]=get(key,create)
        unreal.log(f'PEREULKI_SNOW4K_TEXTURE {key} {result[key].get_path_name()}')
    return result

def main():
    textures=all_textures(True)
    rows={key:dict(path=obj.get_path_name(),size=CONFIG[key]['original_size'],source=CONFIG[key]['sha256'],
                   settings={k:str(obj.get_editor_property(k)) for k in settings(key)}) for key,obj in textures.items()}
    write_report('Textures.json',rows)
    unreal.log(f'PEREULKI_SNOW4K_IMPORTED {len(rows)}')
if __name__=='__main__':main()
