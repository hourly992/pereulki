from pathlib import Path
import unreal as u,json,struct,sys
w=Path(__file__).resolve().parents[2]/'Transfer/BusStop08'
sys.path.insert(0,str(Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))/'Scripts/unreal'))
from courtyard5 import setup
s=setup()
B='/Game/Pereulki/BusStop08/'
data=json.loads((w/'stop.json').read_text(encoding='utf8'))
tools=u.AssetToolsHelpers.get_asset_tools()
E=u.MaterialEditingLibrary
def setp(o,**kwargs):
 for k,v in kwargs.items():o.set_editor_property(k,v)
 return o
def save(o):
 if not s.assets.save_loaded_asset(o,False):raise RuntimeError(o.get_name())
def existing(n):return s.assets.load_asset(B+n) if s.assets.does_asset_exist(B+n) else None
def texture(t,typ):
 name=data['tex'][t['index']]
 tex=existing(name)
 if not tex:
  task=setp(u.AssetImportTask(),filename=str(w/(name+'.png')),destination_path=B.rstrip('/'),destination_name=name,automated=True,save=False)
  tools.import_asset_tasks([task]);tex=task.get_objects()[0]
  setp(tex,compression_settings=getattr(u.TextureCompressionSettings,'TC_'+{'NORMAL':'NORMALMAP','COLOR':'BC7','MASKS':'MASKS'}[typ]),srgb=typ=='COLOR',flip_green_channel=typ=='NORMAL',virtual_texture_streaming=False,max_texture_size=2048)
  save(tex)
 return tex
def material(m):
 name=m['name'];mat=existing(name)
 if mat:return mat
 mat=tools.create_asset(name,B.rstrip('/'),u.Material,u.MaterialFactoryNew())
 setp(mat,two_sided=True)
 h=0
 def node(kind):
  nonlocal h
  h+=260
  return E.create_material_expression(mat,getattr(u,'MaterialExpression'+kind),-600,h-520)
 def sample(t,typ):
  return setp(node('TextureSample'),texture=texture(t,typ),sampler_type=getattr(u.MaterialSamplerType,'SAMPLERTYPE_'+typ))
 def connect(prop,n,out=''):
  if not E.connect_material_property(n,out,getattr(u.MaterialProperty,'MP_'+prop)):raise RuntimeError(prop)
 def scalar(v):return setp(node('Constant'),r=float(v))
 p=m['pbrMetallicRoughness']
 if 'baseColorTexture'in p:connect('BASE_COLOR',sample(p['baseColorTexture'],'COLOR'),'RGB')
 else:connect('BASE_COLOR',setp(node('Constant3Vector'),constant=u.LinearColor(*p['baseColorFactor'])))
 if 'normalTexture'in m:
  t=m['normalTexture'];n=sample(t,'NORMAL')
  mul=setp(node('Multiply'),const_b=1.)
  strength=t.get('scale',1.)
  v=setp(node('Constant3Vector'),constant=u.LinearColor(strength,strength,1.,1.))
  E.connect_material_expressions(n,'RGB',mul,'A');E.connect_material_expressions(v,'',mul,'B');connect('NORMAL',mul)
 if 'metallicRoughnessTexture'in p:
  n=sample(p['metallicRoughnessTexture'],'MASKS');connect('ROUGHNESS',n,'G')
  if p.get('metallicFactor',1):connect('METALLIC',n,'B')
  if 'occlusionTexture'in m:connect('AMBIENT_OCCLUSION',n,'R')
 else:
  connect('METALLIC',scalar(p.get('metallicFactor',1)));connect('ROUGHNESS',scalar(p.get('roughnessFactor',1)))
 E.recompile_material(mat);save(mat);return mat
def mesh(i,mat):
 name='SM_Stop08_'+str(i)
 asset=existing(name)
 if asset:return asset
 raw=(w/f'{i}.bin').read_bytes();nv,nt=struct.unpack_from('<II',raw)
 vs=list(struct.iter_unpack('<8f',raw[8:8+nv*32]))
 tri=list(struct.iter_unpack('<III',raw[8+nv*32:]))
 d=u.new_object(u.DynamicMesh);u.GeometryScript_UVs.set_num_uv_sets(d,1)
 buf=u.GeometryScriptSimpleMeshBuffers(vertices=[u.Vector(*v[:3]) for v in vs],triangles=[u.IntVector(*t) for t in tri],normals=[u.Vector(*v[3:6]) for v in vs],uv0=[u.Vector2D(*v[6:]) for v in vs])
 u.GeometryScript_MeshEdits.append_buffers_to_mesh(d,buf,material_id=0,defer_change_notifications=True)
 opt=u.GeometryScriptCreateNewStaticMeshAssetOptions(enable_recompute_normals=False,enable_recompute_tangents=True,enable_nanite=False,enable_collision=True,collision_mode=u.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
 asset,res=u.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(d,B+name,opt)
 if not asset:raise RuntimeError(name)
 asset.set_material(0,mat);save(asset);u.log('BUS_PART %s %d %d'%(name,nt,asset.get_num_triangles(0)))
 return asset
items=[]
for i,m in enumerate(data['mats']):
 mat=material(m);items.append((mesh(i,mat),mat))
actors=s.actors.get_all_level_actors()
old=[a for a in actors if '5127654428'in a.get_actor_label() and a.get_name()=='StaticMeshActor_3548']
assert len(old)==1
for i,(asset,mat) in enumerate(items):
 name='DG08_Winter_'+mat.get_name()
 a=next((x for x in actors if x.get_actor_label()==name),None)
 pos=u.Vector(-7330,1954,23);rot=u.Rotator(roll=0,pitch=0,yaw=-120.5)
 if not a:a=s.actors.spawn_actor_from_class(u.StaticMeshActor,pos,rot)
 a.modify();a.set_actor_label(name);a.set_folder_path('BusStop08')
 a.set_actor_location_and_rotation(pos,rot,False,True)
 a.set_actor_scale3d(u.Vector(1,-1,1))
 c=a.static_mesh_component;c.modify();c.set_static_mesh(asset);c.set_material(0,mat)
 c.set_mobility(u.ComponentMobility.STATIC)
 c.set_collision_profile_name('BlockAll' if i in (0,2,5,6,8,10,12,15) else 'NoCollision')
a=old[0];a.modify();a.set_editor_property('is_editor_only_actor',True)
c=a.static_mesh_component;c.modify();c.set_visibility(False,False);c.set_hidden_in_game(True,False);c.set_collision_profile_name('NoCollision')
assert s.levels.save_current_level()
u.log('BUS_SAVED_18')
