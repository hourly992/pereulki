"""Read the same exposed upper faces used by the existing Street snow meshes.
Run with NumPy and Shapely 2.1, e.g.
python Scripts/export/snow4k_footprint.py . path/to/work
This is a read-only survey. Never rebuild or write a mesh.
"""
from pathlib import Path
import numpy as np
import shapely
import sys, json, hashlib, collections
from time import perf_counter

def footprint(project,work):
    start=perf_counter()
    sys.path.insert(0,str(project/'Scripts/export'))
    import prepare_fresh_paving_snow as old
    from transfer_format import read_json, MeshData, matrix
    survey=read_json(project/'Transfer/StreetSnow/Survey.json')
    manifest=read_json(project/'Transfer/FreshPavingSnow/Manifest.json')
    scene_hash,scan=old.read_surfaces(project/'Transfer')
    if not (scene_hash==survey['source_scene_sha256']==manifest['source_scene_sha256'] and
            scan.counts==manifest['source_triangles']):
        raise RuntimeError("The paving export and Street are out of sync")
    print('Survey',scan.counts,flush=True)
    found=[(i,part) for i,area in old.exposed_paving(scan) for part in old.polygon_parts(area)
           if part.area>old.MIN_AREA]
    idx=np.array([i for i,f in found],dtype=int)
    kinds=scan.kinds[idx]
    faces=np.asarray([f for i,f in found])
    info=dict(scene_sha256=scene_hash, survey_counts=dict(collections.Counter(item[2] for item in survey['slots'])),
              source_faces=scan.counts, projected={}, extra={})
    # The memorial uses a separate mesh with five material slots not in the old survey.
    # Its pavers and grout are a pedestrian approach. Read the actual projected top faces.
    scene=read_json(project/'Transfer/Data/street.json')
    materials={m['id']:m['name'] for m in read_json(project/'Transfer/Data/materials.json')['materials']}
    entries={m['id']:m for m in scene['meshes']}
    import_lookup=read_json(project/'Reports/StreetImport.json')['actors']
    additions=[]
    slots=[]
    for row in scene['instances']:
        if not (row['active'] and row['enabled'] and not row['forceRenderingOff'] and row['lodLevel']<=0):
            continue
        entry=entries[row['mesh']]
        names=[materials.get(k,'') for k in row['materials']]
        if row['name']!='Approach' or 'PavingGrout' not in names or not any(k.startswith('MemorialPaver_') for k in names):
            continue
        mesh=MeshData(entry,project/'Transfer'/entry['file'])
        trans=np.asarray(matrix(row['matrix'])).reshape(4,4)
        points=(np.asarray(mesh.vertices)@trans[:3,:3].T+trans[:3,3])[:,[2,0,1]]
        for k,name in enumerate(names):
            if name!='PavingGrout' and not name.startswith('MemorialPaver_'):continue
            faces3=points[np.array(mesh.submeshes[k][1]).reshape(-1,3)]
            axes=np.cross(faces3[:,1]-faces3[:,0],faces3[:,2]-faces3[:,0])
            pick=(np.abs(axes[:,2])>2*old.MIN_AREA)&(np.linalg.norm(axes[:,:2],axis=1)<np.abs(axes[:,2])*.65)
            if np.any(pick):
                additions.extend(shapely.polygons(faces3[pick,:,:2]))
                slots.append([import_lookup[row['id']]['actor'], k, name])
    if len(slots)!=5:raise ValueError('Unexpected memorial approach shape')
    extra=shapely.union_all(additions,grid_size=.001)
    info['extra']['memorial']=dict(slots=slots,xy=extra.bounds,area_m2=extra.area)
    print(info['extra'],flush=True)
    del scene,import_lookup,entries,materials
    for kind in ['walk','road']:
        group=faces[kinds==kind]
        area=float(np.sum(shapely.area(group)))
        if abs(area-manifest['area_m2'][kind])>.02:raise RuntimeError('Paving area mismatch for '+kind)
        print(kind,len(group),area,shapely.total_bounds(group),flush=True)
        info['projected'][kind]=dict(pieces=len(group),area_m2=area,xy=shapely.total_bounds(group).tolist())
        # Preserve mm-precision outer contours and holes, discard sub-centimetre geometric cracks.
        merged=shapely.union_all(group,grid_size=.001)
        if kind=='walk':
            merged=shapely.union(merged,extra,grid_size=.001)
        merged=shapely.set_precision(merged,0.)
        poly=list(old.polygon_parts(merged))
        xy,rings=shapely.get_coordinates(shapely.get_rings(np.asarray(poly)),return_index=True)
        contours,parents=shapely.get_rings(np.asarray(poly),return_index=True)
        holes=np.r_[False,parents[1:]==parents[:-1]]
        np.savez_compressed(work/(kind+'_footprint.npz'),xy=xy,starts=np.r_[0,np.flatnonzero(rings[1:]!=rings[:-1])+1,len(xy)],
                            holes=holes,parents=parents)
        (work/(kind+'_footprint.wkb')).write_bytes(shapely.to_wkb(merged))
        info['projected'][kind].update(union_area_m2=merged.area,contours=len(holes),parts=len(poly))
        print(kind,'parts',len(poly),'contours',len(holes),'vertices',len(xy),round(perf_counter()-start,1),flush=True)
    # Independent height and classification checks are possible without re-opening the UE map.
    np.savez_compressed(work/'reference_faces.npz',bounds=shapely.bounds(faces),planes=scan.planes[idx],
                        kind=kinds,area=shapely.area(faces),centroids=shapely.get_coordinates(shapely.point_on_surface(faces)))
    (work/'geometry.json').write_text(json.dumps(info,indent=2,ensure_ascii=False),encoding='utf-8')
    print('OK',perf_counter()-start)
if __name__=='__main__':
    footprint(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
