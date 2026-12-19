"""Assign snow material overrides on the saved Street level or verify it after reload.
The initial pass records a reversible slot diff and original map hash under Transfer/Snow4K.
Requires snow4k_materials, snow4k_textures and the existing street_snow survey.
No save occurs during verification. Apply by setting PEREULKI_SNOW4K_APPLY=1.
"""
import json, os, sys, hashlib
from pathlib import Path
from collections import Counter
import unreal
sys.dont_write_bytecode=True
root=Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir()))
sys.path[:0]=[str(Path(__file__).resolve().parent),str(root/'Scripts/unreal')]
from courtyard5 import setup,snapshot,hash_manifest,emit,MAP
from street_snow import inputs
from snow4k_materials import run as load_materials, PATHS
from snow4k_textures import MANIFEST as kit, SOURCE, write_report

STREET=root/'Content/Pereulki/Maps/Street.umap'
DECISIONS=SOURCE/'Assignments.json'
PREVIOUS="e5f2d9db9b0286a1035c607708280597484bd07e02f76b40e094a8242660765e"
def digest(file):
    with file.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
def extra_guard(context):
    light={}
    flags={}
    for a in context.actors.get_all_level_actors():
        for c in a.get_components_by_class(unreal.LightComponentBase):
            row=[]
            for key in ('intensity','light_color','temperature','use_temperature','cast_shadows',
                        'volumetric_scattering_intensity','indirect_lighting_intensity','attenuation_radius',
                        'outer_cone_angle','inner_cone_angle','mobility','visible'):
                try:value=c.get_editor_property(key)
                except Exception:continue
                if key=='light_color':
                    row.append([key,[value.r,value.g,value.b,value.a]])
                else:row.append([key,str(value)])
            light[a.get_name()+'/'+c.get_name()]=row
        for c in a.get_components_by_class(unreal.StaticMeshComponent):
            k=a.get_name()+'/'+c.get_name()
            flags[k]=[str(c.get_collision_profile_name()),c.is_visible(),
                      str(c.get_editor_property('mobility')),bool(c.get_editor_property('cast_shadow')),
                      bool(c.get_editor_property('hidden_in_game'))]
    write_report('Lights.json',light)
    write_report('MeshState.json',flags)
    return dict(light_components=len(light),lights_digest=hash_manifest(light),mesh_state=hash_manifest(flags))

def capture(context):
    actors,bindings,lights=snapshot(context)
    return dict(actors=len(actors),slots=len(bindings),actors_sha256=hash_manifest(actors),
                lighting_sha256=hash_manifest(lights),**extra_guard(context)), bindings

def all_parts(context):
    return {f'{a.get_name()}/{c.get_name()}':(a,c) for a in context.actors.get_all_level_actors()
            for c in a.get_components_by_class(unreal.StaticMeshComponent)}
def decision(context,components,bindings):
    tile_plan=json.loads((SOURCE/'Tiles.json').read_text(encoding='utf-8'))
    _,survey,surfaces=inputs(context)
    if not survey['source_scene_sha256']==tile_plan['scene_sha256']==kit['field']['scene_sha256']:
        raise RuntimeError('Unrelated source survey')
    tiles=tile_plan['tiles']
    seen=set()
    counts=Counter()
    choices={}
    raw=kit['field']['extra']
    def bind(key,role,purpose):
        if key in choices:raise ValueError('Snow assigned twice: '+key)
        if role=='Keep':raise ValueError('Invalid override request')
        choices[key]=[bindings[key].split('.')[0],role,purpose]
        counts[purpose]+=1
    for k,(c,i,kind) in surfaces.items():
        a=components[k.split(':')[0]][0]
        if kind=='lawn':bind(k,'Fresh','lawn')
        elif kind=='walk':bind(k,'Footpath','walk')
        elif kind=='road' and a.get_actor_label()==raw['ramp']['label'] and i==raw['ramp']['slot']:
            bind(k,'Footpath','pedestrian_ramp')
        elif kind=='road':counts['unchanged_road']+=1
        else: raise ValueError(kind)
    memorial={(name,i):source for name,i,source in raw['memorial']['slots']}
    for partkey,(actor,part) in components.items():
        mesh=part.get_editor_property('static_mesh')
        if not mesh:continue
        name=mesh.get_name()
        for i in range(part.get_num_materials()):
            k=partkey+':'+str(i)
            source=bindings[k].split('.')[0].split('/')[-1]
            if name in tiles:
                if i or name in seen:raise ValueError('Unexpected snow mesh binding '+name)
                seen.add(name)
                role,category,nvertices,ntri,on_walk,on_road=tiles[name]
                if not source.startswith(('M_StreetSnow_','M_House5Snow','M_Snow004_FreshPaving')):
                    raise ValueError('Unexpected snow source '+source)
                if role!='Keep':bind(k,role,category)
                else:
                    if on_walk:raise ValueError('Untreated pedestrian coverage: '+name)
                    counts['unchanged_'+category]+=1
            elif (actor.get_name(),i) in memorial:
                if not source.startswith('MI_'+memorial[actor.get_name(),i]+'_'):
                    raise ValueError('Unexpected memorial material '+source)
                bind(k,'Footpath','memorial')
            elif source=='M_StreetSnow_LawnPile':bind(k,'Fresh','lawn_mound')
            elif source=='M_House5Snow':
                bind(k,'Shoulder' if actor.actor_has_tag('Pereulki.Courtyard5.CurbSnow') else 'Fresh','house5_bank')
            elif source=='M_House5Snow_Approach' and actor.get_actor_label()=='PavedApron':
                bind(k,'Footpath','apron')
    if seen!=set(tiles):raise ValueError('Untreated tiled meshes: '+str(set(tiles)-seen))
    for k,n in {'lawn':642,'walk':17,'pedestrian_ramp':1,'unchanged_road':18,'memorial':5,'lawn_mound':37,
                'house5_bank':15,'apron':1}.items():
        if counts[k]!=n:raise RuntimeError('Surface count mismatch '+k+' '+str(counts))
    return dict(source_level=MAP,counts=dict(counts),planned_slots=choices,tiles=len(seen),
                original_map_sha256=digest(STREET),slot_hash_before=hash_manifest(bindings))

def validate(plan,now,bindings):
    if now!=plan['protected']:
        diff={k:[plan['protected'].get(k),v] for k,v in now.items() if plan['protected'].get(k)!=v}
        raise RuntimeError('Protected scene property differs: '+str(diff))
    allowed=plan['planned_slots']
    rest={k:v for k,v in bindings.items() if k not in allowed}
    if hash_manifest(rest)!=plan['untouched_sha256']:raise RuntimeError('Material outside the allowed snow slots changed')
    for key,(_,role,purpose) in allowed.items():
        if bindings.get(key,'').split('.')[0]!=PATHS[role]:raise RuntimeError('Missing snow at '+key+' '+purpose)
    return dict(slot_hash_after=hash_manifest(bindings),unchanged_slots=len(rest),updated_slots=len(allowed),
                by_material=dict(Counter(row[1] for row in allowed.values())),by_purpose=plan['counts'],
                protected=now,tiles=plan['tiles'],original_map_sha256=plan['original_map_sha256'])

def main():
    apply=os.environ.get('PEREULKI_SNOW4K_APPLY')=='1'
    context=setup()
    mats=load_materials(False)
    parts=all_parts(context)
    now,bindings=capture(context)
    if DECISIONS.exists():
        plan=json.loads(DECISIONS.read_text(encoding='utf-8'))
    else:
        if not apply or digest(STREET)!=PREVIOUS:raise ValueError('Missing assignment record for this version of Street.')
        plan=decision(context,parts,bindings)
        plan['protected']=now
        plan['untouched_sha256']=hash_manifest({k:v for k,v in bindings.items() if k not in plan['planned_slots']})
        emit(DECISIONS,plan)
    if apply and hash_manifest(bindings)==plan['slot_hash_before']:
        if now!=plan['protected']:raise RuntimeError('Unexpected scene revision')
        for key,(old,role,purpose) in plan['planned_slots'].items():
            partkey,i=key.split(':')
            part=parts[partkey][1]
            if part.get_material(int(i)).get_path_name().split('.')[0]!=old:raise ValueError('Unexpected edit '+key)
            part.modify()
            part.set_material(int(i),mats[role])
        now,bindings=capture(context)
        validate(plan,now,bindings)
        if not context.levels.save_current_level():raise RuntimeError('Saving Street failed')
    result=validate(plan,now,bindings)
    result['street_sha256']=digest(STREET)
    result['phase']='applied' if apply else 'verified'
    if not apply:
        from validate_street_navigation import prepare_physics, run
        physics=prepare_physics()
        world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
        groups=run(world,root/'Transfer')
        probes=sum(g['probes'] for g in groups)
        passed=sum(g['passed'] for g in groups)
        result['navigation']={'passed':passed,'total':probes,'checked_meshes':physics['checkedMeshes']}
        write_report('Navigation.json',dict(physics=physics,groups=groups))
        if not probes or passed!=probes:raise RuntimeError(f'Navigation divergence {passed}/{probes}')
    write_report('Applied.json' if apply else 'Verified.json',result)
    unreal.log('PEREULKI_SNOW4K_STREET '+json.dumps(result))
if __name__=='__main__':main()
