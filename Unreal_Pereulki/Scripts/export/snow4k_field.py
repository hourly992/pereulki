"""Bake world XY -> signed distances and foot traffic parameters. No landscape or mesh edits.
Usage: python Scripts/export/snow4k_field.py <project> <work>   (NumPy, Shapely 2.1).
Run snow4k_footprint.py first. The result is gameplay-independent and deterministic.
"""
from pathlib import Path
import numpy as np
import shapely
import sys, json, time, math

ORIGIN = (-560., -496.)
EXTENT = (1088., 728.)
N = 4096
STEP = np.array(EXTENT) / N
LIMIT = .90
def smooth(a,b,x):
    t = np.clip((x-a)/(b-a),0,1)
    return t*t*(3.-2.*t)

def linbox(a,xradius,yradius):
    # Separable finite filter, widths defined in world metres.
    for axis,r in ((0,yradius),(1,xradius)):
        w = int(round(r/STEP[1-axis]))
        if w<1: continue
        s = 2*w+1
        ar=np.swapaxes(a, 0,axis)
        out=np.empty_like(ar)
        for start in range(0,N,256):
            last=min(N,start+256)
            v=np.pad(ar[:,start:last],[(w+1,w),(0,0)],mode='edge')
            np.cumsum(v,axis=0,out=v,dtype='float64')
            out[:,start:last]=(v[s:]-v[:-s])/s
        a=np.swapaxes(out,0,axis)
    return a

def sdf(geometry):
    # Analytic point-to-segment distance on real contours, not a raster of triangle edges.
    shapely.prepare(geometry)
    x,y=[a+(np.arange(N)+.5)*d for a,d in zip(ORIGIN,STEP)]
    inside=shapely.contains_xy(geometry,x[None,:],y[:,None])
    result=np.full(N*N,LIMIT**2,dtype='f')
    contours=shapely.segmentize(shapely.get_rings(shapely.get_parts(geometry)),.8)
    vertices,idx=shapely.get_coordinates(contours,return_index=True)
    mask=idx[:-1]==idx[1:]
    starts=vertices[:-1][mask]
    ends=vertices[1:][mask]
    grid=np.mgrid[-9:10,-7:8].reshape(2,-1)
    for i in range(0,len(starts),2304):
        a,b=starts[i:i+2304],ends[i:i+2304]
        u,v=((a+b)*.5-ORIGIN).T/STEP[:,None]
        j=u.astype(np.int32)[:,None]+grid[1]
        k=v.astype(np.int32)[:,None]+grid[0]
        if j.min()<0 or k.min()<0 or j.max()>=N or k.max()>=N:
            raise RuntimeError('A contour is too close to the atlas edge')
        dx=x[j]-a[:,0,None]
        dy=y[k]-a[:,1,None]
        ax,ay=(b-a).T[:,:,None]
        h=np.clip((dx*ax+dy*ay)/np.maximum(ax*ax+ay*ay,1e-14),0.,1.)
        d2=(dx-ax*h)**2+(dy-ay*h)**2
        np.minimum.at(result,(k*N+j).ravel(),d2.ravel().astype('f'))
    result=np.sqrt(result.reshape(N,N))
    result[~inside]*=-1.
    return result

def field_orientation(w):
    # Structure tensor of the contour normals at two scales. The long sidewalks
    # run along -28 degrees, many crossing paths are roughly orthogonal.
    p=linbox(smooth(-.23,.23,w),.3,.3)
    gy,gx=np.gradient(p,*STEP[::-1])
    n1=.46947*gx+.88295*gy
    n2=.88295*gx-.46947*gy
    a,b=(linbox(linbox(v*v,1.66,1.66),1.25,1.25) for v in (n1,n2))
    t=(a+.004)/(a+b+.008)
    return smooth(.23,.77,t).astype('f')

def noise(u,v,seed):
    # Low-frequency spatial modulation. No external image source or per-frame randomness.
    i,j=np.floor(u).astype('int32'),np.floor(v).astype('int32')
    h=smooth(0.,1.,u-i); k=smooth(0.,1.,v-j)
    def value(x,y):
        a=(x.astype('uint32')*np.uint32(0x9E3779B1))^(y.astype('uint32')*np.uint32(0x85EBCA77))^np.uint32(seed)
        a=(a^(a>>16))*np.uint32(0x7feb352d)
        a=(a^(a>>15))*np.uint32(0x846ca68b)
        a=a^(a>>16)
        return a.astype('float32')*(1./4294967296.)
    return (1.-k)*((1.-h)*value(i,j)+h*value(i+1,j))+k*((1.-h)*value(i,j+1)+h*value(i+1,j+1))

def control(x,y):
    # Independent wavelengths in a continuous world field keep neighbouring patches connected.
    u=.883*x-.4695*y
    v=.4695*x+.883*y
    wx=(noise(u*.58,v*.62,685)-.5)*.59
    wy=(noise(u*.69,v*.51,707)-.5)*.71
    m=noise((u+wx)*.166,(v+wy)*.237,190)
    a=noise((u+wx)*.362,(v+wy)*.486,223)
    b=noise((u+.3*v+wx)*.95,(v-.3*u+wy)*1.07,29)
    c=noise((u+.23*v)*1.75,(v-.23*u)*2.1,741)
    return np.clip(.5+1.35*(.42*m+.36*a+.16*b+.06*c-.5),0,1)

def sample(field,xy):
    p=(xy-ORIGIN)/STEP-.5
    i,j=np.floor(p).astype('i').T
    s,t=(p-np.column_stack((i,j))).T
    return ((1.-s)*field[j,i]+s*field[j,i+1])*(1.-t)+((1.-s)*field[j+1,i]+s*field[j+1,i+1])*t

def build(project,work):
    info=json.loads((work/'geometry.json').read_text(encoding='utf-8'))
    t0=time.perf_counter()
    geo={k:shapely.from_wkb((work/(k+'_footprint.wkb')).read_bytes()) for k in ('walk','road')}
    # Recover the short pedestrian ramp tagged as parking asphalt in the old survey.
    sys.path.insert(0,str(project/'Scripts/unreal'))
    from transfer_format import read_json, MeshData, matrix
    survey=read_json(project/'Transfer/StreetSnow/Survey.json')
    scene=read_json(project/'Transfer/Data/street.json')
    if not scene['sourceSceneSha256']==info['scene_sha256']==survey['source_scene_sha256']:
        raise RuntimeError('Street exports disagree')
    crossing=[it for it in survey['slots'] if it[2]=='road' and 'пешеходный переход' in it[3].lower()]
    if len(crossing)!=1: raise RuntimeError('Cannot identify the House 5 pedestrian ramp.')
    key,slot,_,title=crossing[0]
    row=next(x for x in scene['instances'] if x['id']==key)
    mesh=next(x for x in scene['meshes'] if x['id']==row['mesh'])
    data=MeshData(mesh,project/'Transfer'/mesh['file'])
    tr=np.asarray(matrix(row['matrix'])).reshape(4,4)
    points=(np.asarray(data.vertices)@tr[:3,:3].T+tr[:3,3])[:,[2,0]]
    ramp=shapely.union_all(shapely.polygons(points[np.array(data.submeshes[slot][1]).reshape(-1,3)]),grid_size=.001)
    if not 4.0<ramp.area<7.0:raise ValueError(ramp.area)
    ramp=shapely.set_precision(ramp,0.)
    info['extra']['ramp']={'id':key,'slot':slot,'label':title,'area_m2':ramp.area,'xy':ramp.bounds}
    del scene,mesh,data
    # Heal only sub-10 cm cracks caused by triangulation. No changes to the underlying actors.
    walk=shapely.union(geo['walk'],ramp)
    road=shapely.difference(geo['road'],walk)
    fields=[]
    for name,g in [('walk',walk),('road',road)]:
        g=shapely.set_precision(g,0.)
        g=shapely.buffer(shapely.buffer(g,.046,quad_segs=3),-.046,quad_segs=3)
        g=shapely.simplify(g,.004)
        if not shapely.is_valid(g):raise ValueError('Bad geometry')
        field=sdf(g)
        fields.append(field)
        print(name,'projected',round(g.area,2),'raster',round(float((field>0).sum()*STEP.prod()),2),'s',time.perf_counter()-t0,flush=True)
    w,r=fields
    direction=field_orientation(w)
    # A short path runs north/south into the actual clearable strip of House 5.
    X,Y=[a+(np.arange(N,dtype='f')+.5)*d for a,d in zip(ORIGIN,STEP)]
    special=(1.-smooth(1.7,3.8,np.abs(X[None,:]-13.0)))*(1.-smooth(2.,3.2,np.abs(Y[:,None]-9.5)))
    direction*=1.-special
    patch=np.zeros((N,N),dtype='f')
    ii,jj=np.nonzero(w>-.88)
    patch[ii,jj]=control(X[jj],Y[ii])
    atlas=np.stack([.5+w/(2*LIMIT),direction,patch,.5+r/(2*LIMIT)],axis=-1)
    atlas=np.round(np.clip(atlas*255.,0.,255.)).astype('uint8')
    np.save(work/'street_field.npy',atlas)
    probes=np.load(work/'reference_faces.npz')
    q={}
    for name in ['walk','road']:
        mask=probes['kind']==name
        xy=probes['centroids'][mask]
        area=probes['area'][mask]
        dist=sample(w,xy)
        q[name]={'face_samples':int(len(area)), 'positive_walk_centres':int((dist>0.).sum()),
                 'area_weighted_positive_centres':float(area[dist>0].sum()/area.sum()),
                 'area_weighted_outside_tolerance':float(area[dist<-.16 if name=='walk' else dist>.16].sum()/area.sum())}
        print(name,q[name],flush=True)
    info.update(origin=ORIGIN,extent=EXTENT,distance_limit_m=LIMIT,dimensions=[N,N],probe_results=q,
                atlas_channels=['walk signed distance','sidewalk alignment','patch exposure','road signed distance'])
    (work/'field.json').write_text(json.dumps(info,ensure_ascii=False,indent=2),encoding='utf-8')
    print('done',time.perf_counter()-t0,flush=True)
if __name__=='__main__':build(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
