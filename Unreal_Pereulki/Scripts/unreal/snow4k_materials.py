"""Street's world-anchored 4K snow. Profile roles are selected by snow4k_street.py.
Every output uses the same normalised weights. No WPO, opacity mask, decals or change
to the existing depth, collision, shovel logic or time of day.
"""
from pathlib import Path
import sys, json, hashlib, os
import unreal
sys.dont_write_bytecode=True
sys.path.insert(0,str(Path(__file__).resolve().parent))
from snow4k_textures import (PROJECT,BASE,MANIFEST,CONFIG,EDITOR as E,ASSETS as A,TOOLS,
                             profile,sampler,path_for,all_textures,save,write_report)
sys.path.insert(0,str(PROJECT/'Scripts/materials'))
from import_materials import Graph

FOLDER=BASE+'/Materials'
DYNAMIC='/Game/Pereulki/Gameplay/SnowTrial/M_Snow004_WalkwayCrisp'
ORIGINAL='/Game/Pereulki/StreetSnow/FreshPaving/M_Snow004_FreshPaving'
ROLES=('Fresh','Footpath','Shared','Shoulder','Shovel')
PATHS={r:(DYNAMIC if r=='Shovel' else FOLDER+'/M_Snow4K_'+r) for r in ROLES}
KEY='Pereulki4KGraph'
KIND='Pereulki4KRole'
LEGACY='Pereulki4KOriginalGraph'
CHANNELS=('BASE_COLOR','ROUGHNESS','NORMAL','SPECULAR','AMBIENT_OCCLUSION','METALLIC')
WIDTHS=(3,1,3,1,1,1)

def prop(name):return getattr(unreal.MaterialProperty,'MP_'+name)
def sample(g,textures,key,uv,suffix=''):
    name='S4_'+key+suffix
    node=g.tex(name,textures[key],uv,sampler(key))
    # A shared wrap sampler saves sampler slots. The gradient strips must clamp
    # vertically and repeat horizontally, the control field clamps in both axes.
    if profile(key) not in ('Mask16','StreetField'):
        node.set_editor_property('sampler_source',unreal.SamplerSourceMode.SSM_WRAP_WORLD_GROUP_SETTINGS)
    return node

def layer(g,textures,group,uv,suffix=''):
    return {key:sample(g,textures,group+'_'+key,uv,suffix)
            for key in ('BaseColor','NormalDX','ORM','Height16')}

def fresh_layer(g,tex,point,near,mode,chunkuv):
    # The *same* projection and lighting response are used at the path lip,
    # on the old lawn floor, and on mounds. Use carried UVs on flying snow.
    uv=g.custom('01 | Fresh. Wind ripples in metres',2,"""
        float2 p=P.xy*.01+P.z*float2(.0031,-.0027);
        float2 w=float2(sin(dot(p,float2(.91,.34))+1.1*cos(p.y*.82)),
                        sin(dot(p,float2(-.35,1.34))+.74*cos(p.x*1.05)));
        float2 q=float2(dot(p,float2(.946,.324)),dot(p,float2(-.324,.946)))+.082*w;
        return lerp(q*float2(.92,1.28)/max(Metres,.5), U*.73, Carry);
    """,P=point,U=chunkuv,Carry=mode,Metres=g.scalar('Fresh_Tile_m',2.45))
    a=layer(g,tex,'Fresh',uv)
    grain_uv=g.custom('01 | Crystals. Oblique fine detail',2,"""
        float2 p=(P.xy + P.z*float2(-.41,.63))*.01;
        return lerp(float2(dot(p,float2(.451,-.893)),dot(p,float2(.893,.451)))/.395,
                    U*2.7,Carry);
    """,P=point,U=chunkuv,Carry=mode)
    grain=sample(g,tex,'Fresh_NormalDX',grain_uv,'_Grain')
    broad=g.custom('01 | Snow depth at a different scale',2,
        'return lerp((P.xy+P.z*float2(.24,-.58))/713.,U*.43,Carry);',P=point,U=chunkuv,Carry=mode)
    depth=sample(g,tex,'Fresh_SnowDepth',broad)
    color=g.custom('01 | Natural snow reflectance',3,"""
        float broad=clamp(1.0+(D-.5)*.63,.944,1.052);
        float brightness=clamp(.997+(H-.5)*.24,.934,1.054);
        float y=dot(Albedo,float3(.2126,.7152,.0722));
        return saturate(lerp(y.xxx,Albedo,.65)*brightness*broad*Gain);
    """,D=(depth,'R'),H=(a['Height16'],'R'),Albedo=(a['BaseColor'],'RGB'),Gain=g.scalar('Fresh_Albedo',1.025))
    detail=g.custom('01 | Fine crystals and soft wind ripples',3,"""
        float2 s=Macro.xy*float2(.92,1.28);
        float2 slope=float2(dot(s,float2(.946,-.324)),dot(s,float2(.324,.946)));
        float2 grain=float2(dot(Fine.xy,float2(.451,.893)),dot(Fine.xy,float2(-.893,.451)));
        return float3((slope*Strength+grain*.36*Falloff),0.);
    """,Macro=(a['NormalDX'],'RGB'),Fine=(grain,'RGB'),Falloff=near,Strength=g.scalar('Fresh_Relief',1.07))
    orm=g.custom('01 | Fresh AO, roughness, metallic',3,
        'return float3(S.r,clamp(S.g,.71,.985),S.b);',S=(a['ORM'],'RGB'))
    return color,detail,orm,(a['Height16'],'R'),(depth,'R')

SHADER=Path(__file__).with_name('snow4k_layers.ush')
MATERIAL_SETTINGS={
    'FreshSize':('Fresh_Tile_m',2.45), 'Gain':('Fresh_Albedo',1.025),
    'FreshRelief':('Fresh_Relief',1.07), 'WalkSize':('Walked_Tile_m',4.04),
    'IceSize':('Icy_Tile_m',3.68), 'Inset':('Edge_Inset_m',.19),'Width':('Edge_Width_m',.79),
    'Bias':('Ice_Patch_Bias',0.),'FrostLift':('Ice_Haze',.462),'TrackRelief':('Walked_Relief',.78),
    'IceRelief':('Ice_Relief',1.04),'Minimum':('Ice_Roughness_Min',.34)}
def obj(g,key,texture,kind):
    return g.node('TextureObjectParameter',parameter_name=key,texture=texture,sampler_type=kind)
def original_road(g):
    # The original asset is only read. The new shared shader uses the same sampling
    # directions and all three previous texture references on vehicle lanes.
    mat=A.load_asset(ORIGINAL)
    if not mat or A.get_metadata_tag(mat,'PereulkiFreshPaving')!='7':
        raise ValueError('Road shader changed. Check its projection before rebuilding the shared role.')
    references={n.get_editor_property('texture').get_name():n.get_editor_property('texture')
        for n in E.get_material_expressions(mat) if isinstance(n,unreal.MaterialExpressionTextureSampleParameter2D)}
    mapping={'RoadColor':('Color','COLOR'),'RoadRough':('Roughness','MASKS'),'RoadNormal':('NormalDX','NORMAL')}
    return {pin:obj(g,'Snow004_'+m,references['T_Snow004_'+m],getattr(unreal.MaterialSamplerType,'SAMPLERTYPE_'+typ))
            for pin,(m,typ) in mapping.items()}
def mix_surfaces(g,tex,point,face,mode,uv,depth,role):
    geo=MANIFEST['field']
    ox,oy=geo['origin']; ex,ey=geo['extent']
    atlas=g.custom('01 | Street XY in metres. Clamp at the survey limits',2,
        f'return saturate((P.xy*.01-float2({ox},{oy}))/float2({ex},{ey}));',P=point)
    field=sample(g,tex,'StreetField',atlas)
    vertex=g.node('VertexColor') if role in ('Shared','Shoulder','Shovel') else None
    zero=g.node('Constant',r=0.)
    args=dict(P=point,Face=face,PixelRange=depth,Field=(field,'RGBA'),Carry=mode,LocalUV=uv,
              Lip=(vertex,'R') if role in ('Shovel','Shared') else zero,
              Detail=(vertex,'G') if role=='Shovel' else zero,
              Crown=(vertex,'B') if role=='Shoulder' else zero)
    args.update({key:g.scalar(*conf) for key,conf in MATERIAL_SETTINGS.items()})
    maps={'FDepth':'Fresh_SnowDepth','WearMap':'Wear','EdgeMask':'FreshToWalk_Mask16','IceMask':'WalkToIce_Mask16'}
    for group in ('Fresh','Walked','Icy'):
        for short,full in [('Color','BaseColor'),('Normal','NormalDX'),('Height','Height16'),('ORM','ORM')]:
            maps[group[0]+short]=group+'_'+full
    args.update({pin:obj(g,'S4_'+key,tex[key],sampler(key)) for pin,key in maps.items()})
    if role=='Shared':args.update(original_road(g))
    code=SHADER.read_text(encoding='utf-8')
    for candidate in ('Shared','Shovel','Shoulder'):
        code=code.replace('_S4_'+candidate.upper()+'_','1' if role==candidate else '0')
    parameters=[]
    for name in args:
        inp=unreal.CustomInput()
        inp.set_editor_property('input_name',name)
        parameters.append(inp)
    extra=[]
    for name,num in (('NormalOut',3),('SurfaceOut',4)):
        output=unreal.CustomOutput()
        output.set_editor_property('output_name',name)
        output.set_editor_property('output_type',getattr(unreal.CustomMaterialOutputType,'CMOT_FLOAT'+str(num)))
        extra.append(output)
    node=g.node('Custom',description='02 | Snow. Conditional PBR samples for '+role,code=code,
                output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT3,inputs=parameters,additional_outputs=extra)
    for pin,value in args.items():g.link(value,node,pin)
    result={'BASE_COLOR':node,'NORMAL':(node,'NormalOut')}
    for slot,comp in [('AMBIENT_OCCLUSION','r'),('ROUGHNESS','g'),('METALLIC','b'),('SPECULAR','a')]:
        result[slot]=g.custom('03 | '+slot,1,'return PackedSurface.'+comp+';',PackedSurface=(node,'SurfaceOut'))
    return result

def build(role,tex):
    path=PATHS[role]
    signature=hashlib.sha256((Path(__file__).read_bytes()+role.encode()+SHADER.read_bytes()+
                              (PROJECT/'Transfer/Snow4K/Manifest.json').read_bytes())).hexdigest()
    asset=A.load_asset(path) if A.does_asset_exist(path) else None
    if asset and A.get_metadata_tag(asset,KEY)==signature:return asset
    if asset and role!='Shovel' and A.get_metadata_tag(asset,KIND)!=role:
        raise ValueError('Asset was not made by this snow tool: '+path)
    if not asset:
        if role=='Shovel':raise RuntimeError('Expected the original shovel material.')
        asset=TOOLS.create_asset(path.split('/')[-1],FOLDER,unreal.Material,unreal.MaterialFactoryNew())
    if not asset:raise RuntimeError('Failed material '+path)
    asset.modify()
    for node in reversed(list(E.get_material_expressions(asset))):
        E.delete_material_expression(asset,node)
    if list(E.get_material_expressions(asset)):raise RuntimeError('Previous expressions remain in '+path)
    if A.get_metadata_tag(asset,LEGACY):A.remove_metadata_tag(asset,LEGACY)
    asset.set_editor_property('blend_mode',unreal.BlendMode.BLEND_OPAQUE)
    asset.set_editor_property('tangent_space_normal',False)
    g=Graph(asset,defer_outputs=True)
    point=g.node('WorldPosition',world_position_shader_offset=unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
    face=g.transform(g.node('Constant3Vector',constant=unreal.LinearColor(0,0,1,1)),'TANGENT','WORLD')
    mode=g.scalar('ChunkMode',0.) if role=='Shovel' else g.node('Constant',r=0.)
    uv=g.node('TextureCoordinate') if role=='Shovel' else g.node('Constant2Vector',r=0.,g=0.)
    dist=g.node('PixelDepth')
    if role=='Fresh':
        near=g.custom('01 | Suppress distant grain shimmer',1,
                      'return 1.-smoothstep(205.,1375.,D);',D=dist)
        color,detail,orm=fresh_layer(g,tex,point,near,mode,uv)[:3]
        normal=g.custom('02 | World-space snow normal',3,"""
            float3 n=normalize(N);
            float3 relief=Detail-n*dot(Detail,n);
            return normalize(n+relief);
        """,N=face,Detail=detail)
        outputs={'BASE_COLOR':color,'ROUGHNESS':g.custom('03 | Roughness',1,'return ORM.g;',ORM=orm),
                 'NORMAL':normal,'SPECULAR':g.node('Constant',r=.24),
                 'AMBIENT_OCCLUSION':g.custom('03 | Ambient occlusion',1,'return ORM.r;',ORM=orm),
                 'METALLIC':g.custom('03 | Metalness',1,'return ORM.b;',ORM=orm)}
    else:outputs=mix_surfaces(g,tex,point,face,mode,uv,dist,role)
    for k,node in outputs.items():g.output(node,k)
    g.connect_outputs()
    if role!='Shovel' and not E.has_material_usage(asset,unreal.MaterialUsage.MATUSAGE_NANITE):
        E.set_base_material_usage(asset,unreal.MaterialUsage.MATUSAGE_NANITE,True)
    E.layout_material_expressions(asset)
    E.recompile_material(asset)
    A.set_metadata_tag(asset,KIND,role)
    A.set_metadata_tag(asset,KEY,signature)
    if role=='Shovel':A.set_metadata_tag(asset,'PereulkiWalkwayCrisp','Snow4K')
    save(asset)
    unreal.log(f'PEREULKI_SNOW4K_GRAPH {role} {path} {len(E.get_material_expressions(asset))} nodes')
    return asset

def verify_graph(role,asset):
    if not asset or A.get_metadata_tag(asset,KIND)!=role:raise ValueError(role+' missing')
    nodes=E.get_material_expressions(asset)
    if not all(E.get_material_property_input_node(asset,prop(key)) for key in CHANNELS):
        raise ValueError('Unconnected PBR input '+role)
    for blocked in ('WORLD_POSITION_OFFSET','OPACITY_MASK'):
        if E.get_material_property_input_node(asset,prop(blocked)):
            raise ValueError('Unexpected geometric change on '+role)
    names=set()
    params={}
    for node in nodes:
        if isinstance(node,(unreal.MaterialExpressionTextureSampleParameter2D,unreal.MaterialExpressionTextureObjectParameter)):
            tex=node.get_editor_property('texture')
            if not tex:raise ValueError('Missing texture on '+role)
            names.add(tex.get_path_name().split('.')[0])
        if isinstance(node,unreal.MaterialExpressionScalarParameter):
            params[str(node.get_editor_property('parameter_name'))]=node.get_editor_property('default_value')
    expected={path_for(k) for k in CONFIG if role!='Fresh' or k.startswith('Fresh_')}
    if not expected<=names:raise ValueError('Missing kit input on '+role+' '+str(expected-names))
    if role=='Shared':
        origin=A.load_asset(ORIGINAL)
        allowed={n.get_editor_property('texture').get_path_name().split('.')[0] for n in E.get_material_expressions(origin)
                 if isinstance(n,unreal.MaterialExpressionTextureSampleParameter2D)}
        expected.update(allowed)
    if names!=expected:raise ValueError('Unexpected source textures: '+str(names-expected))
    if role=='Shovel' and params.get('ChunkMode')!=0.: raise ValueError('Missing carried-snow switch')
    return dict(name=asset.get_path_name(),nodes=len(nodes),textures=sorted(names),parameters=params,hash=A.get_metadata_tag(asset,KEY))

def run(build_graphs=False):
    tex=all_textures(False)
    if build_graphs:A.make_directory(FOLDER)
    mats={}
    checks={}
    for r in ROLES:
        obj=build(r,tex) if build_graphs else A.load_asset(PATHS[r])
        checks[r]=verify_graph(r,obj)
        mats[r]=obj
    write_report('Materials.json' if build_graphs else 'CheckedMaterials.json',checks)
    unreal.log(f'PEREULKI_SNOW4K_MATERIALS {len(mats)} verified')
    return mats
if __name__=='__main__':run(True)
