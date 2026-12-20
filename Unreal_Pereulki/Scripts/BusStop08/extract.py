from pathlib import Path
import numpy as np,struct,json
w=Path(__file__).resolve().parents[2]/'Transfer/BusStop08'
f=open(w/'BusStop_Winter.glb','rb')
g=json.loads(f.read(struct.unpack_from('<I',f.read(20),12)[0]))
f.read(8);raw=f.read()
def view(i):
 v=g['bufferViews'][i];start=v.get('byteOffset',0);return raw[start:start+v['byteLength']]
def acc(i):
 a=g['accessors'][i];return np.frombuffer(view(a['bufferView']),{5126:'<f4',5123:'<u2',5125:'<u4'}[a['componentType']],offset=a.get('byteOffset',0)).reshape(a['count'],-1)
mats=g['materials'];names=[]
for i,im in enumerate(g['images']):
 name='T_Stop08_%02d'%i
 (w/(name+'.png')).write_bytes(view(im['bufferView']));names.append(name)
parts=[[] for m in mats]
for n in g['nodes']:
 for p in g['meshes'][n['mesh']]['primitives']:
  t=p['attributes'];pos=acc(t['POSITION']).copy();norm=acc(t['NORMAL']).copy()
  if 'rotation'in n:
   x,y,z,q=n['rotation'];assert x==y==0
   for v in (pos,norm):v[:,:2]=v[:,:2]@np.array([[1-2*z*z,2*q*z],[-2*q*z,1-2*z*z]])
  pos+=n.get('translation',[0,0,0])
  uv=acc(t['TEXCOORD_0']) if 'TEXCOORD_0'in t else np.zeros((len(pos),2))
  parts[p['material']].append((np.hstack([pos[:,[2,0,1]]*100,norm[:,[2,0,1]],uv]),acc(p['indices']).reshape(-1,3)[:,[0,2,1]]))
for i,ls in enumerate(parts):
 vs=[];ts=[];off=0
 for v,t in ls:
  vs.append(v);ts.append(t.astype('i8')+off);off+=len(v)
 v=np.vstack(vs);t=np.vstack(ts)
 (w/f'{i}.bin').write_bytes(struct.pack('<II',len(v),len(t))+v.astype('<f4').tobytes()+t.astype('<I').tobytes())
 print(i,mats[i]['name'],len(t))
(w/'stop.json').write_text(json.dumps(dict(mats=mats,tex=[names[t['source']] for t in g['textures']])),encoding='utf8')
