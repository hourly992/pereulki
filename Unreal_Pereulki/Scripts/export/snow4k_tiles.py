"""Classify existing shared top/edge meshes from the original UE transfer.
Run after snow4k_field.py. This only records assignment decisions for real mesh names.
"""
from pathlib import Path
import numpy as np
import sys, json, gzip, hashlib, collections
from time import perf_counter

def leaf(tile):
    return '_'.join(('m' if x<0 else 'p')+f'{abs(x):02}' for x in tile)
def classify(project,work):
    field=np.load(work/'street_field.npy',allow_pickle=False)
    ref=json.loads((work/'field.json').read_text(encoding='utf-8'))
    t0=perf_counter()
    factor=4096./np.asarray(ref['extent'])
    origin=np.asarray(ref['origin'])
    alltiles={}
    def scan(folder,entry,prefix,role):
        name=prefix+leaf(entry['tile'])
        with gzip.open(project/'Transfer'/folder/entry['file'],'rt',encoding='utf-8') as f:raw=json.load(f)
        pts=np.asarray(raw['points'],dtype='f')[:,:2]+entry['origin'][:2]
        tri=np.asarray(raw['triangles'],dtype='i')
        if len(tri)!=entry['triangles']:raise ValueError(name)
        # Sample vertices and centres. A conservative 60 cm halo includes long edges
        # and partial tiles. Near the border use one shader on both adjacent meshes.
        pxy=np.vstack((pts,pts[tri].mean(axis=1)))
        ix,iy=np.clip(np.floor((pxy-origin)*factor).astype('i'),0,4095).T
        w=field[iy,ix,0].astype('f')*(1.8/255.)-.9
        r=field[iy,ix,3].astype('f')*(1.8/255.)-.9
        near_walk=bool(w.max()>-.6)
        near_road=bool(r.max()>-.54)
        if role in ('top','fill'):
            target=('Shared' if near_road else 'Footpath') if near_walk else 'Keep'
        elif role=='bank':
            target='Shoulder' if near_walk else 'Keep'
        elif role=='contact':
            target='Shoulder' if near_walk else 'Fresh'
        else: raise ValueError(role)
        alltiles[name]=[target,role,len(pts),len(tri),int((w>0).sum()),int((r>0).sum())]
    for folder in ('FreshPavingSnow','FreshSnowEdges','StreetSnowContacts'):
        m=json.loads((project/'Transfer'/folder/'Manifest.json').read_text(encoding='utf-8'))
        assert ref['scene_sha256']==m.get('source_scene_sha256',m.get('source'))
        if folder=='FreshPavingSnow':
            for e in m['tiles']:scan(folder,e,'SM_FreshSnow_','top')
        elif folder=='FreshSnowEdges':
            for e in m['tiles']:scan(folder,e,'SM_'+e['kind']+'_','fill')
        else:
            for e in m['curbs']:scan(folder,e,'SM_StreetSnowContact_','contact')
            for e in m['protected']:scan(folder,e,'SM_House5Boundary_','contact')
            for e in m['deposits']['pavement']['tiles']:scan(folder,e,'SM_RoadSnowContact_','bank')
        print(folder,len(alltiles),round(perf_counter()-t0,1),flush=True)
    ct=collections.Counter((v[1],v[0]) for v in alltiles.values())
    print(ct,flush=True)
    assert all(v[4]==0 for v in alltiles.values() if v[0]=='Keep')
    out=project/'Transfer/Snow4K/Tiles.json'
    out.parent.mkdir(exist_ok=True,parents=True)
    out.write_text(json.dumps({'scene_sha256':ref['scene_sha256'],'columns':['material','role','vertices','triangles','samples_walk','samples_road'],'tiles':alltiles},indent=1)+'\n',encoding='utf-8')
if __name__=='__main__':classify(*[Path(a).resolve() for a in sys.argv[1:3]])
