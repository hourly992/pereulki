"""Запекает верх и видимые боковые кромки свежего снега по геометрии Street.

Запуск вне Unreal, Python 3 с NumPy и Shapely 2.1. Не меняет исходный Transfer.
"""

from argparse import ArgumentParser
from collections import Counter, defaultdict
from dataclasses import dataclass
import gzip
import json
from math import floor, sin, sqrt
from pathlib import Path
import sys

import numpy as np
import shapely
from shapely.geometry import Polygon
from shapely.strtree import STRtree

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "unreal"))
from street_snow_profile import KIND
from transfer_format import MeshData, matrix, read_json, transform_point, vector_to_unreal


# Все размеры в метрах. Сетка совмещает точки обрезки соседних треугольников.
GRID = .001
MIN_AREA = .00000045
TILE = 64
EDGE_WIDTH = .095
DEPTH = .077
JOIN_RADIUS = .18
JOIN_STEP = .083
SEAM_GAP = .024
PAVING = {"road", "walk"}
MARKINGS = {"Warm white road paint", "RoadPaint"}


@dataclass
class Surface:
    surfaces: np.ndarray
    planes: np.ndarray
    kinds: np.ndarray
    counts: dict
    paint: np.ndarray


def read_surfaces(transfer):
    scene = read_json(transfer / "Data/street.json")
    materials = {item["id"]: item["name"] for item in read_json(transfer / "Data/materials.json")["materials"]}
    by_mesh = {item["id"]: item for item in scene["meshes"]}
    faces, kinds, paint = [], [], []
    counts = Counter()
    for row in scene["instances"]:
        if not (row["active"] and row["enabled"] and not row["forceRenderingOff"] and row["lodLevel"] <= 0):
            continue
        entry = by_mesh[row["mesh"]]
        names = [materials.get(key) for key in row["materials"]]
        underground = row["name"].startswith("Подземная парковка 5/7 ·")
        slots = [
            (i, "paint" if name in MARKINGS else KIND[name])
            for i, name in enumerate(names[:len(entry["submeshes"])])
            if entry["submeshes"][i]["indexCount"]
            and (name in MARKINGS or (name in KIND and name != "AsphaltArris"
                                      and not (underground and KIND[name] in PAVING)))
        ]
        if not slots:
            continue
        mesh = MeshData(entry, transfer / entry["file"])
        pose = matrix(row["matrix"])
        points = np.array([vector_to_unreal(transform_point(pose, point)) for point in mesh.vertices])
        for slot, kind in slots:
            topology, indices = mesh.submeshes[slot]
            if topology != "Triangles":
                continue
            indices = np.array(indices).reshape(-1, 3)
            tris = points[indices]
            if kind == "paint":
                paint.append(np.concatenate((tris.mean(axis=1), points[np.unique(indices)])))
                continue
            axes = np.cross(tris[:, 1] - tris[:, 0], tris[:, 2] - tris[:, 0])
            nz = abs(axes[:, 2])
            # Вертикальные ступени и стенки бордюра не принадлежат поверхности дороги.
            top = (nz >= 2 * MIN_AREA) & (np.linalg.norm(axes[:, :2], axis=1) < nz * 1.15)
            if mesh.normals:
                transform_z = np.array(pose[4:7])
                if abs(transform_z[0]) < 1e-8 and abs(transform_z[2]) < 1e-8 and transform_z[1] > 0:
                    normals = np.array(mesh.normals)[indices].mean(axis=1)
                    top &= normals[:, 1] > .03
            selected = tris[top]
            if len(selected):
                faces.append(selected)
                kinds.extend([kind] * len(selected))
                counts[kind] += len(selected)
    faces = np.concatenate(faces)
    kinds = np.array(kinds)
    axes = np.cross(faces[:, 1] - faces[:, 0], faces[:, 2] - faces[:, 0])
    gradients = -axes[:, :2] / axes[:, 2, None]
    origin_z = faces[:, 0, 2] - (gradients * faces[:, 0, :2]).sum(axis=1)
    shapes = shapely.set_precision(shapely.polygons(faces[:, :, :2]), GRID)
    good = shapely.area(shapes) > MIN_AREA
    if not paint:
        raise RuntimeError("В исходной карте не найдена дорожная разметка для проверки.")
    return scene["sourceSceneSha256"], Surface(shapes[good], np.column_stack((gradients, origin_z))[good],
                                               kinds[good], dict(counts), np.concatenate(paint))


def polygon_parts(shape):
    if shape.geom_type == "Polygon":
        if not shape.is_empty:
            yield shape
    elif hasattr(shape, "geoms"):
        for member in shape.geoms:
            yield from polygon_parts(member)


def height(plane, x, y):
    return plane[0] * x + plane[1] * y + plane[2]


def positive_overlap(shape, delta):
    """Пересечение двух треугольников выпуклое. Обрезаем его по равенству высот."""
    for polygon in polygon_parts(shape):
        vertices = list(polygon.exterior.coords)[:-1]
        values = [height(delta, *point) for point in vertices]
        boundary = []
        for i, (x, y) in enumerate(vertices):
            a, b = values[i - 1], values[i]
            if (a > 0) != (b > 0):
                px, py = vertices[i - 1]
                alpha = a / (a - b)
                boundary.append((px + (x - px) * alpha, py + (y - py) * alpha))
            if b > 0:
                boundary.append((x, y))
        if len(boundary) >= 3:
            yield Polygon(boundary)


def exposed_paving(survey):
    names = survey.kinds
    paving = np.flatnonzero(np.isin(names, tuple(PAVING)))
    obstacle = STRtree(survey.surfaces)
    # Обрабатываем партиями: перекрытия считаются только у одной пары реальных поверхностей.
    for start in range(0, len(paving), 4096):
        active = paving[start:start + 4096]
        left, right = obstacle.query(survey.surfaces[active], predicate="intersects")
        unique = active[left] != right
        left, right = left[unique], right[unique]
        overlap = shapely.intersection(survey.surfaces[active[left]], survey.surfaces[right], grid_size=GRID)
        usable = shapely.area(overlap) > MIN_AREA
        left, right, overlap = left[usable], right[usable], overlap[usable]
        delta = survey.planes[right] - survey.planes[active[left]]
        # То, что лежит под дорогой, её не срезает. При равной высоте газон и бордюр имеют приоритет.
        preference = np.where(names[right] == "lawn", .004, np.where(names[right] == "curb", -.004,
                                    np.where(right < active[left], .00025, -.00025)))
        delta[:, 2] += preference
        xy, rows = shapely.get_coordinates(overlap, return_index=True)
        values = (xy * delta[rows, :2]).sum(axis=1) + delta[rows, 2]
        low, high = np.full(len(overlap), np.inf), np.full(len(overlap), -np.inf)
        np.minimum.at(low, rows, values)
        np.maximum.at(high, rows, values)
        mask = defaultdict(list)
        for i in np.flatnonzero(high > 0):
            if low[i] > 0:
                mask[left[i]].append(overlap[i])
            else:
                mask[left[i]].extend(positive_overlap(overlap[i], delta[i]))
        for local, original in enumerate(active):
            region = survey.surfaces[original]
            if local in mask:
                blocked = shapely.union_all(mask[local], grid_size=GRID)
                if blocked.geom_type == "GeometryCollection":
                    blocked = shapely.union_all(list(polygon_parts(blocked)), grid_size=GRID)
                if not blocked.is_empty and blocked.area > 0.:
                    region = shapely.difference(region, blocked, grid_size=GRID)
            if shapely.area(region) > MIN_AREA:
                yield original, region
        if start % 16384 == 0:
            print(f"Проверено поверхностей покрытия: {min(start+len(active),len(paving))}/{len(paving)}", flush=True)


def find_lips(shapes, planes, paving_index):
    """Ищем открытые кромки, в том числе у ступеньки между двумя покрытиями."""
    starts, ends, owners = [], [], []
    for i, shape in enumerate(shapes):
        for ring in [shape.exterior, *shape.interiors]:
            xy = np.asarray(ring.coords)
            starts.extend(xy[:-1])
            ends.extend(xy[1:])
            owners.extend([i] * (len(xy)-1))
    a, b, owners = np.asarray(starts), np.asarray(ends), np.asarray(owners)
    edge = b-a
    length = np.linalg.norm(edge, axis=1)
    valid = length > .0015
    a, b, owners, edge, length = a[valid], b[valid], owners[valid], edge[valid], length[valid]
    outward = edge[:, [1, 0]] * (1., -1.) / length[:, None]
    mid = (a+b)*.5
    adjacent = mid + outward*.004
    other_side = highest_at(paving_index, planes, adjacent)
    elevation = (mid*planes[owners, :2]).sum(axis=1) + planes[owners, 2]
    visible = other_side < elevation - JOIN_STEP
    open_lips = a[visible], b[visible], owners[visible], outward[visible]

    # Закрываем только волосяные стыки, где с обеих сторон подтверждено мощение.
    inner_probe = mid + outward*.0012
    missing = ~np.isfinite(highest_at(paving_index, planes, inner_probe))
    grade_change = np.isfinite(other_side) & (abs(other_side-elevation) > .0007)
    candidates = np.flatnonzero(missing | grade_change)
    if not len(candidates):
        return open_lips, []
    start, end = a[candidates], b[candidates]
    shift = outward[candidates]*SEAM_GAP
    segment = end-start
    outer_checks = np.stack((start+segment*.025+shift, (start+end)*.5+shift,
                             end-segment*.025+shift), axis=1)
    surface = highest_at(paving_index, planes, outer_checks.reshape(-1, 2)).reshape(-1, 3)
    close = (abs(surface-elevation[candidates, None]) < JOIN_STEP).all(axis=1)
    seams = [(a[i], b[i], outward[i], owners[i]) for i in candidates[close]]
    return open_lips, seams


def highest_at(index, planes, xy):
    a, b = index.query(shapely.points(xy), predicate="within")
    height = np.full(len(xy), -np.inf)
    np.maximum.at(height, a, (xy[a]*planes[b, :2]).sum(axis=1) + planes[b, 2])
    return height


def join_base(index, shapes, planes, coords, owners):
    """Снежный верх непрерывен на небольших перепадах между участками мощения."""
    base = (coords*planes[owners, :2]).sum(axis=1) + planes[owners, 2]
    points = shapely.points(coords)
    sample, neighbor = index.query(points, predicate="dwithin", distance=JOIN_RADIUS)
    higher = (coords[sample]*planes[neighbor, :2]).sum(axis=1) + planes[neighbor, 2]
    joins = (higher > base[sample]) & (higher < base[sample]+JOIN_STEP)
    sample, neighbor, higher = sample[joins], neighbor[joins], higher[joins]
    distance = shapely.distance(points[sample], shapes[neighbor])
    np.maximum.at(base, sample, higher - .48*distance)
    return base


def raised_depth(x, y, near):
    edge = min(near / EDGE_WIDTH, 1.)
    edge = edge*edge*(3.-2.*edge)
    # Малый перепад толщины поверх существующего уклона, рельеф совпадает на стыках.
    ripple = .0062*sin(x*.93 + y*1.14) + .0034*sin(x*2.88-y*2.31)
    return DEPTH + ripple - .021*(1.-edge)


def unit(x, y, z):
    length = sqrt(x*x + y*y + z*z)
    return (x/length, y/length, z/length)


def verify_paint_coverage(tiles, paint):
    """Проверяем обе системы старой разметки по вершинам и центрам её граней."""
    caps = []
    for tile in tiles.values():
        ids = np.asarray(tile.triangles)
        tint = np.asarray(tile.colors)[ids, 0]
        caps.append((np.asarray(tile.points) + tile.origin)[ids[(tint == 1.).all(axis=1)]])
    caps = np.concatenate(caps)
    normal = np.cross(caps[:, 1]-caps[:, 0], caps[:, 2]-caps[:, 0])
    valid = abs(normal[:, 2]) > 1e-10
    caps, normal = caps[valid], normal[valid]
    samples, hits = STRtree(shapely.polygons(caps[:, :, :2])).query(
        shapely.points(paint[:, :2]), predicate="intersects")
    base = caps[hits, 0]
    z = base[:, 2] - ((paint[samples, :2]-base[:, :2])*normal[hits, :2]).sum(axis=1) / normal[hits, 2]
    cover = np.full(len(paint), -np.inf)
    np.maximum.at(cover, samples, z-paint[samples, 2])
    if cover.min() < .008:
        raise RuntimeError(f"В {np.count_nonzero(cover < .008)} точках снег не закрывает старую разметку.")
    return {"covered": len(paint), "min_cover_cm": round(float(cover.min())*100, 2)}


class Tile:
    def __init__(self, tile):
        self.tile = tile
        self.origin = (tile[0]*TILE, tile[1]*TILE, 0.)
        self.points = []
        self.normals = []
        self.colors = []
        self.triangles = []
        self.indices = {}
        self.directed_edges = set()

    def add(self, xyz, normal, tint):
        key = *[round(v, 5) for v in xyz], *[round(n, 4) for n in normal], round(tint, 3)
        if key not in self.indices:
            self.indices[key] = len(self.points)
            self.points.append([round(v-o, 5) for v, o in zip(xyz, self.origin)])
            self.normals.append(normal)
            self.colors.append((tint, 0., 0., 1.))
        return self.indices[key]

    def top(self, triangles, xys, heights, plane):
        normal = unit(-plane[0], -plane[1], 1.)
        for tri in triangles:
            # Unreal хранит видимую сторону с обходом по часовой стрелке.
            keys = [tuple(xys[j]) for j in (tri[0], tri[2], tri[1])]
            ids = [self.add((*xy, heights[xy]), normal, 1.) for xy in keys]
            if len(set(ids)) == 3:
                self.add_triangle(ids)

    def add_triangle(self, triangle):
        edges = [(triangle[i], triangle[(i+1) % 3]) for i in range(3)]
        if any(edge in self.directed_edges for edge in edges):
            # В месте стыка нескольких поверхностей оставляем совпадающие позиции,
            # но даём грани собственные индексы. В DynamicMesh ребро принадлежит двум граням.
            ids = list(range(len(self.points), len(self.points)+3))
            for index in triangle:
                self.points.append(self.points[index])
                self.normals.append(self.normals[index])
                self.colors.append(self.colors[index])
            self.triangles.append(ids)
        else:
            self.directed_edges.update(edges)
            self.triangles.append(triangle)

    def wall(self, a, b, normal, plane, elevations):
        base_a, base_b = height(plane, *a), height(plane, *b)
        side = (*normal, 0.)
        rim = unit(normal[0], normal[1], .58)
        end_a = self.add((*a, elevations[a]), rim, .96)
        end_b = self.add((*b, elevations[b]), rim, .96)
        low_a = self.add((*a, base_a-.013), side, .86)
        low_b = self.add((*b, base_b-.013), side, .86)
        if len({end_a, end_b, low_a, low_b}) == 4:
            self.add_triangle((end_a, low_b, low_a))
            self.add_triangle((end_a, end_b, low_b))

    def seam(self, xy, z):
        ids = [self.add((*point, altitude), (0., 0., 1.), .99) for point, altitude in zip(xy, z)]
        if len(set(ids)) == 4:
            self.add_triangle((ids[0], ids[1], ids[2]))
            self.add_triangle((ids[0], ids[2], ids[3]))

    def data(self):
        return {key: getattr(self, key) for key in ("points", "normals", "triangles", "colors")}


def bake(source_hash, survey, output):
    found = [(i, polygon) for i, shape in exposed_paving(survey) for polygon in polygon_parts(shape)
             if polygon.area > MIN_AREA]
    if not found or set(survey.kinds[[i for i, _ in found]]) != PAVING:
        raise RuntimeError("В исходной карте должны быть и дороги, и тротуары.")
    indices = np.array([i for i, _ in found])
    # Делим длинные грани до построения боковин, чтобы стыки совпадали с верхом.
    shapes = shapely.set_precision(np.asarray([s for _, s in found]), 0.)
    shapes = shapely.orient_polygons(shapely.segmentize(shapes, 1.05))
    planes = survey.planes[indices]
    paving_index = STRtree(shapes)
    (a, b, owners, normals), seams = find_lips(shapes, planes, paving_index)
    print(f"Видимые участки покрытия: {len(shapes)}. Отрезки открытой кромки: {len(a)}.", flush=True)
    lip_index = STRtree(shapely.linestrings(np.stack((a, b), axis=1)))
    per_shape = defaultdict(list)
    for i, owner in enumerate(owners):
        per_shape[owner].append(i)
    area = Counter()
    covered = Counter()
    tiles = {}
    thickness = [float("inf"), 0.]
    top_triangles = 0
    for start in range(0, len(shapes), 8192):
        batch = shapes[start:start+8192]
        triangulations = shapely.constrained_delaunay_triangles(batch)
        caps, cap_to_shape = shapely.get_parts(triangulations, return_index=True)
        xy = shapely.get_coordinates(shapely.orient_polygons(caps)).reshape(-1, 4, 2)[:, :3]
        flat = xy.reshape(-1, 2)
        fitted = join_base(paving_index, shapes, planes, flat, start + cap_to_shape.repeat(3))
        query_pair, distances = lip_index.query_nearest(shapely.points(flat), max_distance=EDGE_WIDTH,
                                                        all_matches=False, return_distance=True)
        distance = np.full(len(flat), EDGE_WIDTH)
        distance[query_pair[0]] = distances
        areas = shapely.area(caps)
        cap_groups = defaultdict(list)
        for j, i in enumerate(cap_to_shape):
            cap_groups[i].append(j)
        for local, fragment in enumerate(batch):
            i = start+local
            plane = planes[i]
            tri = cap_groups[local]
            surface = survey.kinds[indices[i]]
            area[surface] += fragment.area
            covered[surface] += areas[tri].sum()
            top_triangles += len(tri)
            center = fragment.centroid
            key = floor(center.x/TILE), floor(center.y/TILE)
            if key not in tiles:
                tiles[key] = Tile(key)
            tile = tiles[key]
            vertex_ids = [j*3+k for j in tri for k in range(3)]
            elevations = {}
            for index in vertex_ids:
                px, py = flat[index]
                if (px, py) not in elevations:
                    depth = raised_depth(px, py, distance[index])
                    thickness[:] = min(thickness[0], depth), max(thickness[1], depth)
                    elevations[(px, py)] = fitted[index] + depth
            tile.top([(j*3,j*3+1,j*3+2) for j in tri], flat, elevations, plane)
            for edge in per_shape[i]:
                start_xy, end_xy = tuple(a[edge]), tuple(b[edge])
                if start_xy in elevations and end_xy in elevations:
                    tile.wall(start_xy, end_xy, normals[edge], plane, elevations)
        print(f"Построен верхний слой: {min(start+len(batch),len(shapes))}/{len(shapes)}", flush=True)
    for start, end, outward, i in seams:
        # Утопленный соединительный участок виден только в самом стыке.
        xy = np.array((start-outward*.023, end-outward*.023,
                       end+outward*SEAM_GAP, start+outward*SEAM_GAP))
        under = join_base(paving_index, shapes, planes, xy, np.full(4, i))
        pair, distances = lip_index.query_nearest(shapely.points(xy), max_distance=EDGE_WIDTH,
                                                  all_matches=False, return_distance=True)
        edge_distance = np.full(4, EDGE_WIDTH)
        edge_distance[pair[0]] = distances
        under += [raised_depth(x, y, d)-.008 for (x, y), d in zip(xy, edge_distance)]
        center = (start+end)*.5
        key = floor(center[0]/TILE), floor(center[1]/TILE)
        if key not in tiles:
            tiles[key] = Tile(key)
        tiles[key].seam(xy, under)
    if any(abs(area[k]-covered[k]) > max(.015, area[k]*.00003) for k in PAVING):
        raise RuntimeError(f"В верхнем слое остались пропуски: {area}, {covered}")
    output.mkdir(parents=True, exist_ok=True)
    manifest = {"source_scene_sha256": source_hash, "source_triangles": survey.counts, "tiles": [],
                "area_m2": dict(area), "top_triangles": top_triangles, "open_edges": len(a),
                "markings": verify_paint_coverage(tiles, survey.paint), "sealed_seams": len(seams),
                "depth_cm": [round(v*100, 2) for v in thickness],
                "edge_length_m": float(np.linalg.norm(b-a, axis=1).sum())}
    for key, tile in sorted(tiles.items()):
        filename = f"Snow_{key[0]:+03d}_{key[1]:+03d}.json.gz"
        with gzip.open(output/filename, "wt", encoding="utf-8") as file:
            json.dump(tile.data(), file, separators=(",", ":"))
        manifest["tiles"].append({"tile": key, "file": filename, "origin": tile.origin,
                                  "triangles": len(tile.triangles), "vertices": len(tile.points)})
    (output/"Manifest.json").write_text(json.dumps(manifest, indent=2)+"\n", encoding="utf-8")
    print(f"Готово: {len(tiles)} участков, {sum(area.values()):.1f} м², верх {top_triangles} треугольников.", flush=True)


if __name__ == "__main__":
    cli = ArgumentParser(description=__doc__)
    cli.add_argument("transfer", type=Path)
    cli.add_argument("output", type=Path)
    args = cli.parse_args()
    source_hash, survey = read_surfaces(args.transfer)
    print("Треугольники исходных покрытий и границ:", survey.counts, flush=True)
    bake(source_hash, survey, args.output)
