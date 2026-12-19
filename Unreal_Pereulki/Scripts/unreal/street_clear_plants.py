"""Street winter pass. Run in UE with PEREULKI_CLEAR_SHRUBS=1 once on the 4K map,
then without that variable to verify. Keep original mixed meshes and filtered LODs separate.
"""
from pathlib import Path
import os, sys, json, hashlib, re
from collections import Counter
import unreal as ue
ROOT=Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
sys.path.insert(0,str(ROOT/'Scripts/unreal'))
sys.dont_write_bytecode=True
from courtyard5 import setup,snapshot,hash_manifest,emit
from street_no_grass import grass_material,valid_mask
from transfer_format import MeshData,vector_to_unreal

BASE='/Game/Pereulki/Winter/TreesOnly'
OUT=ROOT/'Saved/ClearPlants'
STREET=ROOT/'Content/Pereulki/Maps/Street.umap'
ORIGINAL='974e73ea422c6e57c5a12cdd91c9ea3192767a420142ad8a279907ec12faf587'
APPLY=os.environ.get('PEREULKI_CLEAR_SHRUBS')=='1'
def require(ok,what):
    if not ok: raise RuntimeError(str(what))
def digest(path):
    with path.open('rb') as src:return hashlib.file_digest(src,'sha256').hexdigest()

def subset(entry,counts):
    data=MeshData(entry, ROOT/'Transfer'/entry['file'])
    require(len(data.submeshes)==1 and data.submeshes[0][0]=='Triangles',entry['name'])
    idx=data.submeshes[0][1]
    require(not any(data.uvs) and data.colors and data.normals,entry['name'])
    contacts=entry['name'].endswith('Contacts')
    far=entry['name'].endswith('_1') and not contacts
    # PaintedDistrictEdges.Crown emits three rings and two poles. A shrub has
    # two 6-sided crowns, while tree parts have 5, 7 or 8 sides. LOD1 has no shrubs.
    groups=[]; last=-1; start=0
    for i in range(0,len(idx),3):
        tri=idx[i:i+3]
        if i and min(tri)>last:
            groups.append((start,last+1))
            start=last+1
        last=max(last,*tri)
    groups.append((start,last+1))
    require(last+1==len(data.vertices),'Unreferenced vertices')
    keep=[];sizes=Counter()
    for lo,hi in groups:
        n=hi-lo
        sizes[n]+=1
        if contacts:
            # Centre opacity .30 belongs to a shrub, .42 to a tree.
            require(n==10 and data.colors[lo][3] in (77,107) and all(c[3]==0 for c in data.colors[lo+1:hi]),'contact')
            if data.colors[lo][3]==77:
                counts['shrubs_shadows_removed']+=1
                continue
            counts['tree_shadows_kept']+=1
        elif far:
            require(n in (12,14),'LOD1 form')
        else:
            require(n in (17,20,23,26),'LOD0 form')
            if n==20:continue
        keep.extend(range(lo,hi))
    if not contacts and not far:
        require(sizes[20]%2==0 and sizes[23]+sizes[26]==4*sizes[17],'unexpected tree topology')
        counts['shrubs_in_groves']+=sizes[20]//2
        counts['trees_kept']+=sizes[17]
    lookup={v:j for j,v in enumerate(keep)}
    faces=[]
    for a,b,c in zip(idx[::3],idx[1::3],idx[2::3]):
        require((a in lookup)==(b in lookup)==(c in lookup),'overlapping parts')
        if a in lookup:faces.append(ue.IntVector(lookup[a],lookup[c],lookup[b]))
    require(len(faces)==len(idx)//3-(9*counts['shrubs_shadows_removed'] if contacts else 36*sizes[20]),'face count')
    buf=ue.GeometryScriptSimpleMeshBuffers(
        vertices=[ue.Vector(*vector_to_unreal(data.vertices[i],100)) for i in keep],triangles=faces)
    buf.set_editor_property('normals',[ue.Vector(*vector_to_unreal(data.normals[i])) for i in keep])
    buf.set_editor_property('vertex_colors',[ue.LinearColor(*(v/255. for v in data.colors[i])) for i in keep])
    buf.set_editor_property('uv0',[ue.Vector2D(0,0) for i in keep])
    dm=ue.new_object(ue.DynamicMesh)
    ue.GeometryScript_MeshEdits.append_buffers_to_mesh(dm,buf,defer_change_notifications=True)
    require(dm.get_triangle_count()==len(faces),'triangle loss')
    return dm,len(faces)

def prepare(context,groups,sub):
    entries={x['name']:x for x in json.loads((ROOT/'Transfer/Data/street.json').read_text(encoding='utf-8-sig'))['meshes']}
    context.assets.make_directory(BASE)
    totals=Counter(); built={}
    for key,(a,part,name) in groups.items():
        local=Counter()
        names=[name] if name.endswith('Contacts') else [name,name[:-1]+'1']
        path=BASE+'/SM_TreesOnly_'+name
        pieces=[subset(entries[n],local) for n in names]
        totals.update(local)
        options=ue.GeometryScriptCreateNewStaticMeshAssetOptions(enable_recompute_normals=False,enable_recompute_tangents=True,enable_nanite=False,enable_collision=False)
        mat=part.get_material(0)
        if context.assets.does_asset_exist(path):
            filtered=context.assets.load_asset(path)
            require(context.assets.get_metadata_tag(filtered,'TreeFilter')=='Street4K_v1','unexpected existing asset')
        else:
            if len(pieces)==2:
                filtered,result=ue.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh_lods([d for d,n in pieces],path,options)
            else:
                filtered,result=ue.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(pieces[0][0],path,options)
            require(filtered and result==ue.GeometryScriptOutcomePins.SUCCESS,path)
            filtered.set_material(0,mat)
            if len(pieces)==2 and sub is not None:sub.set_lod_screen_sizes(filtered,[1.0,0.15])
            context.assets.set_metadata_tag(filtered,'TreeFilter','Street4K_v1')
            require(context.assets.save_loaded_asset(filtered,False),path)
        built[key]=[path,[n for d,n in pieces]]
    require(totals==Counter(shrubs_in_groves=135,trees_kept=300,shrubs_shadows_removed=135,tree_shadows_kept=300),totals)
    return built,dict(totals)

def guard(c,skip,groups):
    actors,mats,lights=snapshot(c)
    for k in groups:
        a,p=k.split('/')
        for row in actors[a][2]:
            if row[0]==p:row[2]='filtered trees'
    state={}
    for a in c.actors.get_all_level_actors():
        for p in a.get_components_by_class(ue.StaticMeshComponent):
            key=a.get_name()+'/'+p.get_name()
            if key not in skip:state[key]=[p.is_visible(),p.get_editor_property('hidden_in_game'),a.get_editor_property('is_editor_only_actor')]
    return [len(actors),len(mats),*[hash_manifest(v) for v in (actors,mats,lights,state)]]

def run():
    OUT.mkdir(exist_ok=True,parents=True)
    if APPLY:require(digest(STREET)==ORIGINAL,'Street changed since audit')
    c=setup()
    sub=ue.get_editor_subsystem(ue.StaticMeshEditorSubsystem)
    shrubs={}; groups={}; stats=Counter()
    for a in c.actors.get_all_level_actors():
        for p in a.get_components_by_class(ue.StaticMeshComponent):
            mesh=p.get_editor_property('static_mesh')
            if not mesh:continue
            k=a.get_name()+'/'+p.get_name()
            name=mesh.get_name()
            mats=[p.get_material(i) for i in range(p.get_num_materials())]
            is_shrub=name.startswith(('SM_Hedge2m_LOD0_', 'SM_Shrub_LOD0_', 'SM_ShrubV1_LOD0_','SM_ShrubV2_LOD0_','SM_ShrubV3_LOD0_'))
            require(is_shrub==any(m and re.search('hedgeleaves|shrub',m.get_name(),re.I) is not None for m in mats),name)
            count=p.get_instance_count() if isinstance(p,ue.InstancedStaticMeshComponent) else 1
            if is_shrub:
                require(p.get_collision_enabled()==ue.CollisionEnabled.NO_COLLISION and len(mats)==2,name)
                shrubs[k]=(a,p)
                stats['hedges' if name.startswith('SM_Hedge') else 'shrubs']+=count
            grass=[m for m in mats if grass_material(m)]
            if grass:
                if len(grass)==len(mats):
                    require(not p.is_visible() and a.get_editor_property('is_editor_only_actor'),name)
                    stats['grass_excluded']+=1
                else:
                    require(all(valid_mask(m.get_editor_property('parent')) for m in grass),name)
                    stats['grass_masked']+=len(grass)
            hit=re.match(r'SM_(?:TreesOnly_)?((?:5319|8411)_(?:Grove_\d+_0|Contacts))(?:_|$)',name)
            if hit:
                require(p.get_collision_enabled()==ue.CollisionEnabled.NO_COLLISION and len(mats)==1,name)
                groups[k]=(a,p,hit[1])
    require(len(shrubs)==74 and len(groups)==12 and stats==Counter(hedges=24,shrubs=1270,grass_excluded=533,grass_masked=7),stats)
    if APPLY:
        before=guard(c,shrubs,groups)
        built,extra=prepare(c,groups,sub)
        for k,(a,p,name) in groups.items():
            p.modify()
            p.set_static_mesh(c.assets.load_asset(built[k][0]))
        for a,p in shrubs.values():
            p.modify()
            p.set_visibility(False,False)
            p.set_hidden_in_game(True,False)
            if (not a.get_attached_actors() and not a.get_attach_parent_actor() and len(a.get_components_by_class(ue.StaticMeshComponent))==1 and a.get_class().get_name() in ('Actor','StaticMeshActor')):
                a.modify()
                a.set_editor_property('is_editor_only_actor',True)
        plan=dict(protected=before,meshes=built,groves=extra)
    else:
        plan=json.loads((OUT/'Applied.json').read_text(encoding='utf8'))
    require(guard(c,shrubs,groups)==plan['protected'],'Unrelated change')
    for k,(a,p) in shrubs.items():
        require(not p.is_visible() and p.get_editor_property('hidden_in_game'),k)
        if a.get_editor_property('is_editor_only_actor'):stats['excluded_shrub_actors']+=1
    for k,(a,p,name) in groups.items():
        path,counts=plan['meshes'][k]
        mesh=p.get_editor_property('static_mesh')
        require(mesh.get_path_name().split('.')[0]==path and mesh.get_num_lods()==len(counts),name)
        for i,n in enumerate(counts):
            actual=mesh.get_num_triangles(i)
            # UE can build LOD1 by simplifying the filtered LOD0 to 50% of the triangles.
            reduced=(i==1 and abs(actual-counts[0]*0.5)<=4)
            require(actual==n or reduced,(name,i,n,actual))
            if reduced:stats['automatic_lod1']+=1
            if APPLY:counts[i]=actual
    if APPLY:
        require(c.levels.save_current_level(),'Street save failed')
    else:
        from validate_street_navigation import prepare_physics,run as verify
        physics=prepare_physics()
        samples=verify(ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_editor_world(),ROOT/'Transfer')
        stats['navigation']=sum(g['passed'] for g in samples)
        require(stats['navigation']==sum(g['probes'] for g in samples)==31997,'navigation')
    plan.update(stats=dict(stats),map=digest(STREET))
    emit(OUT/('Applied.json' if APPLY else 'Verified.json'),plan)
    ue.log('PLANTS_REPORT '+str(stats)+' '+str(plan['groves']))
if __name__=='__main__':run()
