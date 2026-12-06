"""Достраивает кромки существующего Snow 004 и цельный верх у подъезда №5.

Входы: исходный Transfer и сохранённые буферы прежнего слоя. Размеры в метрах.
Запуск вне Unreal, Python 3 с NumPy и Shapely 2.1.
"""

from argparse import ArgumentParser
from collections import Counter
import gzip
import json
from itertools import product
from math import floor
from pathlib import Path

import numpy as np
import shapely
from shapely.geometry import box
from shapely.strtree import STRtree

from prepare_fresh_paving_snow import GRID, MIN_AREA, TILE, Tile, polygon_parts, read_surfaces


CHUNK = 16
STEP = .25
CURB_NEAR_PAVING = .52
BLEND_WIDTH = .98
MARGIN = 2.
ENTRANCE = box(6.6, 6.5, 20.1, 15.4)
LAWN = (-56.35, -24.4, -150.8)


class Heights:
    def __init__(self, shapes, planes):
        self.shapes = np.asarray(shapes)
        self.planes = planes
        self.index = STRtree(self.shapes)

    def highest(self, xy, radius=0., falloff=0.):
        points = shapely.points(xy)
        if radius == 0.:
            found, owners = self.index.query(points, predicate="intersects")
            coords = xy[found]
        else:
            found, owners = self.index.query(points, predicate="dwithin", distance=radius)
            ends = shapely.shortest_line(points[found], self.shapes[owners])
            coords = shapely.get_coordinates(shapely.get_point(ends, -1))
        z = np.full(len(xy), -np.inf)
        altitude = self.planes[owners, 2] + (coords * self.planes[owners, :2]).sum(axis=1)
        if falloff:
            altitude -= falloff * np.linalg.norm(coords-xy[found], axis=1)
        np.maximum.at(z, found, altitude)
        return z


def read_base(directory):
    manifest = json.loads((directory / "Manifest.json").read_text(encoding="utf-8"))
    triangles = []
    for item in manifest["tiles"]:
        with gzip.open(directory / item["file"], "rt", encoding="utf-8") as file:
            data = json.load(file)
        ids = np.asarray(data["triangles"])
        shades = np.asarray(data["colors"])[ids, 0]
        caps = ids[(shades >= .99).all(axis=1)]
        triangles.append((np.asarray(data["points"]) + item["origin"])[caps])
    xyz = np.concatenate(triangles)
    normal = np.cross(xyz[:, 1] - xyz[:, 0], xyz[:, 2] - xyz[:, 0])
    valid = abs(normal[:, 2]) >= 2. * MIN_AREA
    xyz, normal = xyz[valid], normal[valid]
    grad = -normal[:, :2] / normal[:, 2, None]
    origin = xyz[:, 0, 2] - (grad * xyz[:, 0, :2]).sum(axis=1)
    return manifest["source_scene_sha256"], Heights(shapely.polygons(xyz[:, :, :2]), np.column_stack((grad, origin)))


def paved_deposits(transfer, source_hash):
    """Верх старых снежных оснований только у дороги и тротуара."""
    directory = transfer / "StreetSnowContacts"
    manifest = json.loads((directory / "Manifest.json").read_text(encoding="utf-8"))
    if manifest["source"] != source_hash:
        raise RuntimeError("Старые снежные основания относятся к другой карте.")
    faces = []
    for entry in manifest["deposits"]["pavement"]["tiles"]:
        with gzip.open(directory / entry["file"], "rt", encoding="utf-8") as file:
            geometry = json.load(file)
        ids = np.asarray(geometry["triangles"])
        faces.append((np.asarray(geometry["points"]) + entry["origin"])[ids])
    xyz = np.concatenate(faces)
    normal = np.cross(xyz[:, 1]-xyz[:, 0], xyz[:, 2]-xyz[:, 0])
    valid = abs(normal[:, 2]) >= 2. * MIN_AREA
    xyz, normal = xyz[valid], normal[valid]
    grad = -normal[:, :2]/normal[:, 2, None]
    origin = xyz[:, 0, 2] - (grad * xyz[:, 0, :2]).sum(axis=1)
    return Heights(shapely.polygons(xyz[:, :, :2]), np.column_stack((grad, origin)))



def parts_only(shape):
    return shapely.union_all(list(polygon_parts(shape)), grid_size=GRID)


def smooth(t):
    t = np.clip(t, 0., 1.)
    return t * t * (3.-2.*t)


def closed(shape, radius):
    return shape.buffer(radius, quad_segs=3, join_style="round").buffer(
        -radius, quad_segs=3, join_style="round")


def union_clipped(field, indices, window):
    return parts_only(shapely.union_all(shapely.intersection(field.shapes[indices], window, grid_size=GRID),
                                        grid_size=GRID))


def local_curb_field(paving, curb, window, paved):
    candidates = curb.index.query(window, predicate="intersects")
    selected = candidates[shapely.dwithin(curb.shapes[candidates], paving, CURB_NEAR_PAVING)]
    samples = shapely.get_coordinates(shapely.point_on_surface(curb.shapes[selected]))
    if not len(samples):
        return None
    original = curb.planes[selected, 2] + (samples * curb.planes[selected, :2]).sum(axis=1)
    nearest = shapely.get_coordinates(shapely.get_point(
        shapely.shortest_line(shapely.points(samples), paving), -1))
    near_paving = paved.highest(nearest, .10)
    # Отбрасываем верх подпорных стен и ступени, удалённые по высоте от проезда.
    valid = (original >= near_paving - .17) & (original < near_paving + .40)
    indices = selected[valid]
    if not len(indices):
        return None
    top = union_clipped(curb, indices, window).intersection(paving.buffer(CURB_NEAR_PAVING, quad_segs=3))
    if top.area < MIN_AREA:
        return None
    return top, Heights(curb.shapes[indices], curb.planes[indices])


def local_region(paving, top):
    # Замыкаем узкие стыки блоков и зазор до мощения. За внешнюю грань
    # бордюра ограничение действует даже на вогнутых углах газона.
    filled = closed(top, .064).union(top)
    support = paving.union(filled)
    between = (closed(support, .16).difference(support)
               .intersection(paving.buffer(.18, quad_segs=3))
               .intersection(filled.buffer(.18, quad_segs=3)))
    shoulders = paving.intersection(filled.buffer(BLEND_WIDTH, quad_segs=4))
    return parts_only(shapely.union_all([filled, between, shoulders], grid_size=GRID))


def curb_fit(xy, base, top, field, paving, deposits, region_boundary):
    points = shapely.points(xy)
    distance = shapely.distance(points, top)
    # Запас высоты над фаской закрывает верх камня и швы между блоками.
    crown = field.highest(xy, .095)
    farther = ~np.isfinite(crown)
    if np.any(farther):
        on_edge = shapely.get_coordinates(shapely.get_point(shapely.shortest_line(points[farther], top), -1))
        crown[farther] = field.highest(on_edge, .17)
    surface = base.highest(xy)
    outside = ~np.isfinite(surface)
    if np.any(outside):
        nearest = shapely.get_coordinates(shapely.get_point(shapely.shortest_line(points[outside], paving), -1))
        surface[outside] = base.highest(nearest, .045)
    if not np.isfinite(surface).all():
        raise RuntimeError("У кромки отсутствует исходный слой под примыканием.")
    x, y = xy.T
    irregularity = .009 * np.sin(.79*x+.63*y) + .007 * np.sin(2.15*x-1.6*y)
    width = .77 + .07*np.sin(.22*x-.18*y) + .038*np.sin(.47*x+.62*y)
    fade = smooth(1.-distance / width)
    drift = np.maximum(0., crown + .051 + irregularity - surface) * fade
    drift += .019 * fade * np.sin(np.minimum(distance, width) * np.pi / width)
    z = surface + drift - .013 * (1.-fade)
    # Закрываем выступы прежнего дорожного снега верхом из Snow 004.
    # Конус меньшего уклона скругляет ломаный контур от старого скана.
    old = deposits.highest(xy, .30, .25)
    keep_cover = smooth((BLEND_WIDTH-distance)/.13)
    z += np.maximum(0., old + .026 - z) * keep_cover
    # Скруглённая внешняя кромка оставляет запас над камнем.
    roundover = smooth(1.-shapely.distance(points, region_boundary)/.12)
    z -= .013 * roundover * smooth(1.-distance/.12)
    # В незамощённом зазоре поверхность поднимается до самого снега.
    unpaved = outside & (distance < .18)
    z[unpaved] = np.maximum(z[unpaved], crown[unpaved] + .033 - distance[unpaved] * .33)
    return z, surface


def entrance_fit(xy, base):
    origin = base.highest(xy, .045)
    x, y = xy.T
    distance = shapely.distance(shapely.points(xy), ENTRANCE.boundary)
    # Непрерывный уклон по горизонту, без наследования профиля плиток.
    sample = np.stack([base.highest(xy + shift, .11) for shift in
                      ((0, 0), (.23, 0), (-.23, 0), (0, .23), (0, -.23))])
    sample[~np.isfinite(sample)] = np.broadcast_to(origin, sample.shape)[~np.isfinite(sample)]
    fitted = np.maximum(origin, .55*origin + .45*np.median(sample, axis=0))
    ripple = .006*np.sin(x*1.76+y*.47)+.004*np.sin(x*.81-y*2.37)
    z = origin + (fitted-origin+.059+ripple)*smooth(distance/.61)
    return z, origin


def mesh_cells(region, chunk):
    x, y = chunk
    if region.is_empty:
        return np.empty((0, 3, 2))
    bounds = region.bounds
    xs = np.arange(max(x, floor(bounds[0]/STEP)*STEP), min(x+CHUNK, bounds[2]), STEP)
    ys = np.arange(max(y, floor(bounds[1]/STEP)*STEP), min(y+CHUNK, bounds[3]), STEP)
    gx, gy = np.meshgrid(xs, ys)
    squares = shapely.box(gx.ravel(), gy.ravel(), gx.ravel()+STEP, gy.ravel()+STEP)
    inside = shapely.intersects(squares, region)
    cuts = shapely.intersection(squares[inside], region, grid_size=GRID)
    nonempty = shapely.area(cuts) > MIN_AREA
    triangles = shapely.get_parts(shapely.constrained_delaunay_triangles(cuts[nonempty]))
    if len(triangles) == 0:
        return np.empty((0, 3, 2))
    triangles = triangles[shapely.area(triangles) >= MIN_AREA]
    return shapely.get_coordinates(shapely.orient_polygons(triangles)).reshape(-1, 4, 2)[:, :3]


def exposed_walls(tile, region, container, paving, fit):
    # Боковина строится на открытом крае, а не вдоль границ ячеек сетки.
    for polygon in polygon_parts(shapely.orient_polygons(shapely.segmentize(region, STEP))):
        for ring in [polygon.exterior, *polygon.interiors]:
            a = np.asarray(ring.coords)[:-1]
            b = np.asarray(ring.coords)[1:]
            mid = (a+b)*.5
            edge = b-a
            lengths = np.linalg.norm(edge, axis=1)
            use = ((lengths > .012) & (shapely.distance(shapely.points(mid), container.boundary) > .003)
                   & ~shapely.dwithin(shapely.points(mid), paving, .004))
            if not np.any(use):
                continue
            a, b = a[use], b[use]
            normal = edge[use][:, [1, 0]] * (1., -1.) / lengths[use, None]
            za, ba = fit(a)
            zb, bb = fit(b)
            for u, v, n, zu, zv, low_u, low_v in zip(a, b, normal, za, zb, ba, bb):
                tilt = .93
                rim = (*n*tilt, .3676)
                lower = (*n, 0.)
                i = tile.add((*u, zu), rim, .97)
                j = tile.add((*v, zv), rim, .97)
                k = tile.add((*u, min(zu-.065, low_u-.025)), lower, .91)
                l = tile.add((*v, min(zv-.065, low_v-.025)), lower, .91)
                tile.add_triangle((i, l, k))
                tile.add_triangle((i, j, l))


def mesh_region(tiles, chunk, region, paving, fit, walls=True):
    x, y = chunk
    container = box(x, y, x+CHUNK, y+CHUNK)
    used = parts_only(region.intersection(container))
    xy = mesh_cells(used, chunk)
    if not len(xy):
        return 0
    points, triangle_ids = np.unique(xy.reshape(-1, 2), axis=0, return_inverse=True)
    heights, _ = fit(points)
    if not np.isfinite(heights).all():
        raise RuntimeError("Высота снега не определена на границе.")
    positions = np.column_stack((points, heights))
    triangle_ids = triangle_ids.reshape(-1, 3)
    faces = positions[triangle_ids]
    face_normal = np.cross(faces[:, 1]-faces[:, 0], faces[:, 2]-faces[:, 0])
    normals = np.zeros_like(positions)
    for indices in triangle_ids.T:
        np.add.at(normals, indices, face_normal)
    normals /= np.linalg.norm(normals, axis=1)[:, None]
    key = floor(x/TILE), floor(y/TILE)
    if key not in tiles:
        tiles[key] = Tile(key)
    tile = tiles[key]
    indices = [tile.add(point, tuple(normal), 1.) for point, normal in zip(positions, normals)]
    for i, j, k in triangle_ids:
        tile.add_triangle((indices[i], indices[k], indices[j]))
    if walls:
        exposed_walls(tile, used, container, paving, fit)
    return len(xy)


def courtyard7_clearance(points, normals, triangles, colors, origin, stones):
    """Углы высоких камней двора №7 закрываются с запасом между вершинами сетки."""
    positions = np.asarray(points, dtype=float)
    xy = positions[:, :2] + np.asarray(origin[:2])
    if not len(xy):
        return 0
    anchors = ((30.105, 49.891, .89, .412), (33.60, 53.75, .77, .35), (35.23, 48.80, .88, .37))
    weights = np.zeros(len(xy))
    limit = np.zeros(len(xy))
    for x, y, radius, elevation in anchors:
        distance = np.linalg.norm(xy-(x, y), axis=1)
        influence = smooth((radius-distance)/(radius-.27))
        limit = np.where(influence > weights, elevation, limit)
        weights = np.maximum(weights, influence)
    if not np.any(weights):
        return 0
    shades = np.asarray(colors)[:, 0]
    active = np.flatnonzero((weights > 0) & (shades >= .965))
    if not len(active):
        return 0
    clearance = stones.highest(xy[active], .235, .19) + .040
    intended = np.maximum(clearance, limit[active])
    lift = np.minimum(.133, np.maximum(0., intended-positions[active, 2])) * weights[active]
    lifted = active[lift > .00002]
    if not len(lifted):
        return 0
    positions[active, 2] += lift
    ids = np.asarray(triangles)
    is_top = (shades[ids] == 1.).all(axis=1)
    supported = ids[is_top]
    changed = np.zeros(len(xy), dtype=bool)
    changed[lifted] = True
    bordering = np.unique(supported[changed[supported].any(axis=1)])
    faces = positions[supported]
    field = np.zeros_like(positions)
    plane = np.cross(faces[:, 2]-faces[:, 0], faces[:, 1]-faces[:, 0])
    for column in supported.T:
        np.add.at(field, column, plane)
    for vertex in bordering:
        length = np.linalg.norm(field[vertex])
        if length > 1e-10:
            normals[vertex] = (field[vertex] / length).tolist()
    for vertex in lifted:
        points[vertex][2] = round(float(positions[vertex, 2]), 5)
    return int(len(lifted))



def lawn_audit(base, lawn, paving, region):
    # Веер точек в поле зрения кадра 11_lawn, включая зону вокруг куста.
    angle = np.deg2rad(LAWN[2])
    forward = np.array([np.cos(angle), np.sin(angle)])
    lateral = np.array([-forward[1], forward[0]])
    xy = np.array([np.array(LAWN[:2])+depth*forward+side*lateral
                   for depth in np.arange(1., 10., .10) for side in np.arange(-3., 3., .10)])
    reference = lawn.highest(xy)
    originals = paving.highest(xy)
    grass = ((reference > np.maximum(originals + .032, .10))
             & ~shapely.dwithin(shapely.points(xy), region, .045))
    count = int(grass.sum())
    if not count:
        raise RuntimeError("В ракурсе 11_lawn не найден газон.")
    return {"visible_lawn_samples": count,
            "old_fresh_snow_hits": int(np.isfinite(base.highest(xy[grass])).sum())}


def bake(transfer, previous, target):
    base_hash, base = read_base(previous)
    source_hash, surveyed = read_surfaces(transfer)
    if base_hash != source_hash:
        raise RuntimeError("Исходный слой и данные карты имеют разные версии.")
    paving = np.isin(surveyed.kinds, ("road", "walk"))
    curb = surveyed.kinds == "curb"
    lawn = surveyed.kinds == "lawn"
    paved = Heights(surveyed.surfaces[paving], surveyed.planes[paving])
    stones = Heights(surveyed.surfaces[curb], surveyed.planes[curb])
    lawns = Heights(surveyed.surfaces[lawn], surveyed.planes[lawn])
    deposits = paved_deposits(transfer, source_hash)
    tiles, entrance_tiles = {}, {}
    counts = Counter()
    coverage = []
    progress = 0
    xmin, ymin, xmax, ymax = shapely.total_bounds(base.shapes)
    windows = list(product(range(floor(xmin/CHUNK)*CHUNK, floor(xmax/CHUNK)*CHUNK+1, CHUNK),
                           range(floor(ymin/CHUNK)*CHUNK, floor(ymax/CHUNK)*CHUNK+1, CHUNK)))
    all_bands_near_lawn = []
    for x, y in windows:
        exact = box(x, y, x+CHUNK, y+CHUNK)
        padded = box(x-MARGIN, y-MARGIN, x+CHUNK+MARGIN, y+CHUNK+MARGIN)
        indices = base.index.query(padded, predicate="intersects")
        if not len(indices):
            continue
        footprint = union_clipped(base, indices, padded)
        if exact.intersects(ENTRANCE):
            footpath = parts_only(footprint.intersection(ENTRANCE))
            counts["entranceTriangles"] += mesh_region(entrance_tiles, (x, y), footpath, footprint,
                                                        lambda xy: entrance_fit(xy, base), walls=False)
        found = local_curb_field(footprint, stones, padded, paved)
        if found is None:
            continue
        top, curb_field = found
        region = local_region(footprint, top)
        boundary = region.boundary

        def fit(xy):
            return curb_fit(xy, base, top, curb_field, footprint, deposits, boundary)

        made = mesh_region(tiles, (x, y), region, footprint, fit)
        if made:
            counts["curbTopTriangles"] += made
            counts["curbAreaM2"] += exact.intersection(top).area
            counts["edgeAreaM2"] += exact.intersection(region).area
            edge = exact.intersection(top)
            if not edge.is_empty:
                xy = shapely.get_coordinates(shapely.point_on_surface(shapely.get_parts(edge)))
                stone = curb_field.highest(xy)
                above, _ = fit(xy)
                coverage.extend((above-stone)[np.isfinite(stone)])
            if exact.dwithin(shapely.Point(*LAWN[:2]), 15.):
                all_bands_near_lawn.append(region.intersection(exact))
            progress += 1
            if progress % 40 == 0:
                print(f"Готово участков кромки: {progress}", flush=True)

    audit = lawn_audit(base, lawns, paved, shapely.union_all(all_bands_near_lawn))
    if not tiles or not entrance_tiles or counts["curbAreaM2"] <= 0 or not coverage:
        raise RuntimeError("Рассчитаны неполные кромки или подход к дому №5.")
    if min(coverage) < .016:
        raise RuntimeError(f"Есть верх камня без достаточного снега: {min(coverage)*100:.2f} см.")
    if audit["old_fresh_snow_hits"]:
        raise RuntimeError(f"Исходный дорожный слой всё ещё найден на газоне: {audit}.")
    entries = []
    target.mkdir(parents=True, exist_ok=True)
    for kind, collection in (("Curb", tiles), ("Entrance5", entrance_tiles)):
        for key, tile in sorted(collection.items()):
            if kind == "Curb" and key == (0, 0):
                metrics = courtyard7_clearance(tile.points, tile.normals, tile.triangles,
                                               tile.colors, tile.origin, stones)
                counts["court7_curb_clearance_vertices"] = metrics
            name = f"{kind}_{key[0]:+03d}_{key[1]:+03d}.json.gz"
            with gzip.open(target / name, "wt", encoding="utf-8", compresslevel=4) as output:
                json.dump(tile.data(), output, separators=(",", ":"), allow_nan=False)
            entries.append({"file": name, "kind": kind, "tile": key, "origin": tile.origin,
                            "triangles": len(tile.triangles), "vertices": len(tile.points)})
    metrics = {k: round(v, 2) if isinstance(v, float) else v for k, v in counts.items()}
    metrics["minimum_sampled_curb_cover_cm"] = round(float(min(coverage)*100), 2)
    result = {"source_scene_sha256": source_hash, "tiles": entries, "lawn": audit, "metrics": metrics}
    (target / "Manifest.json").write_text(json.dumps(result, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    print(metrics, audit, f"мешей: {len(entries)}", flush=True)


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--transfer", required=True, type=Path)
    parser.add_argument("--previous", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    bake(args.transfer, args.previous, args.output)
