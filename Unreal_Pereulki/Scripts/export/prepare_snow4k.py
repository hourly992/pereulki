"""Import data for Street. Keep all original PNGs byte-identical.
Python 3.11+ with NumPy and Pillow. Arguments: project, scratch folder, [Snow_4K_UE5.zip].
If the ZIP is omitted, use the twenty verified originals bundled under Transfer/Snow4K.
Run snow4k_footprint.py and snow4k_field.py first. No displacement or object changes.
"""
from pathlib import Path
from contextlib import nullcontext
import io, sys, json, zipfile, hashlib
import numpy as np
from PIL import Image

def sha(path):
    with path.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
def save_if_needed(path,data):
    if path.exists() and sha(path)==hashlib.sha256(data).hexdigest():return
    path.parent.mkdir(parents=True,exist_ok=True)
    path.write_bytes(data)
def encode(data):
    buf=io.BytesIO()
    Image.fromarray(data).save(buf,'PNG',compress_level=4)
    return buf.getvalue()

def prepare(project,work,archive=None):
    folder=project/'Transfer/Snow4K'
    field=json.loads((work/'field.json').read_text(encoding='utf-8'))
    expected='7575272ffb3a2c00cadfca4a4f68c05c9be1a8cc04f5039ae65b4d4ee8e2669d'
    if archive and sha(archive)!=expected:raise ValueError('Unexpected 4K source pack.')
    manifest={'archive_sha256':expected,'source':{},'textures':{},'field':field}
    def register(key,path,profile,limit=4096):
        with Image.open(path) as pic:
            manifest['textures'][key]=dict(file=path.relative_to(folder).as_posix(),sha256=sha(path),
                asset='T_S4_'+key,profile=profile,original_size=list(pic.size),max_size=limit)
    with (zipfile.ZipFile(archive) if archive else nullcontext()) as z:
        if z:
            names=z.namelist()
        else:
            original=json.loads((folder/'Manifest.json').read_text(encoding='utf-8'))['source']
            digest=hashlib.sha256(''.join(f"{p} {v['sha256']}\n" for p,v in original.items()).encode()).hexdigest()
            if digest!='4439b17f92b9953ed9c9f697f9f0b6dfee58a4fd0e774b25a91d943a984f1f5d':
                raise ValueError('Unexpected original file list or hashes.')
            names=list(original)
        if len(names)!=20:raise ValueError('Incomplete kit')
        for filename in names:
            file=Path(filename)
            if file.parent.as_posix() not in ('01_Fresh','02_Walked','03_Icy','04_Transitions') or not file.name.startswith('Snow_'):
                raise ValueError(file)
            data=z.read(filename) if z else (folder/file).read_bytes()
            if not z and hashlib.sha256(data).hexdigest()!=original[filename]['sha256']:
                raise ValueError('Changed source '+filename)
            with Image.open(io.BytesIO(data)) as im:
                im.verify()
            with Image.open(io.BytesIO(data)) as im:
                im.load()
                key=file.stem.removeprefix('Snow_')
                role=key.split('_')[-1]
                bit=data[24]
                if not (im.size==(4096,1024 if role=='Mask16' else 4096) and bit==(16 if role in ('Mask16','Height16') else 8)):
                    raise ValueError(filename)
                spec={'sha256':hashlib.sha256(data).hexdigest(),'size':list(im.size),'bits':bit,'mode':im.mode,'minmax':im.getextrema()}
                manifest['source'][filename]=spec
                if role=='SnowAmountStart':
                    if im.getextrema()!=(255,255):raise RuntimeError('Amount is no longer constant')
                    manifest['initial_coverage']=1.
                elif role=='ORM':
                    if im.getextrema()[2]!=(0,0):raise RuntimeError('Non-zero metalness')
                elif role=='Mask16':
                    a=np.asarray(im)
                    if a[0].mean()<64000 or a[-1].mean()>1000:raise ValueError('Unexpected transition direction')
                save_if_needed(folder/file,data)
                if role not in ('SnowAmountStart','Footprints','Ice'):
                    register(key,folder/file,role,{'SnowDepth':1024,'Height16':2048}.get(role,4096))
    # These four single-channel images are sampled with the same two UV frames.
    # Channel packing preserves every mask and eliminates two fetches per projection.
    channels=('02_Walked/Snow_Walked_Footprints.png','02_Walked/Snow_Walked_Ice.png',
              '03_Icy/Snow_Icy_Footprints.png','03_Icy/Snow_Icy_Ice.png')
    a=np.stack([np.asarray(Image.open(folder/f)) for f in channels],axis=-1)
    target=folder/'Snow4K_Wear.png'
    save_if_needed(target,encode(a))
    register('Wear',target,'Wear')
    manifest['textures']['Wear']['channels']=list(channels)
    if not np.array_equal(a,np.asarray(Image.open(target))):raise ValueError('Mask channel packing')
    control=np.load(work/'street_field.npy',allow_pickle=False)
    assert control.shape==(4096,4096,4) and control.dtype==np.uint8
    target=folder/'Snow4K_StreetField.png'
    save_if_needed(target,encode(control))
    register('StreetField',target,'StreetField')
    if not np.array_equal(control,np.asarray(Image.open(target))):raise ValueError('Street field encoding')
    save_if_needed(folder/'Manifest.json',(json.dumps(manifest,ensure_ascii=False,indent=2)+'\n').encode())
    print('Original maps:',len(manifest['source']),'UE textures:',len(manifest['textures']))
if __name__=='__main__':prepare(*[Path(a).resolve() for a in sys.argv[1:4]])
