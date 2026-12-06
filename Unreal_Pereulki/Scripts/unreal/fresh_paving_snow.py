"""Добавляет в существующую Street объёмный Snow 004 на дороги и тротуары."""

import gzip
import hashlib
import json
from math import dist
import os
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from courtyard5 import emit, hash_manifest, setup, snapshot, transform_values
from import_snow004 import ED, FOLDER as MAPS_FOLDER, Graph
from street_snow import asset_for_tile, inputs, tile_label
from transfer_format import read_json


TAG = "Pereulki.StreetSnow.FreshPaving"
ROOT = "/Game/Pereulki/StreetSnow/FreshPaving"
MATERIAL = ROOT + "/M_Snow004_FreshPaving"
ROLES = {"Color": "COLOR", "NormalDX": "NORMAL", "Roughness": "MASKS"}
MATERIAL_REVISION = "3"


def snow004(context):
    source = context.project / "Transfer" / "SnowTrial" / "Snow004"
    spec = read_json(source / "Source.json")
    if spec["asset"] != "Snow004" or set(spec["maps"]) != set(ROLES):
        raise RuntimeError("Нужны исходные карты ambientCG Snow 004.")
    textures = {}
    for role, record in spec["maps"].items():
        with (source / record["filename"]).open("rb") as file:
            checksum = hashlib.file_digest(file, "sha256").hexdigest()
        path = f"{MAPS_FOLDER}/T_Snow004_{role}"
        asset = context.assets.load_asset(path) if context.assets.does_asset_exist(path) else None
        if not (checksum == record["sha256"] and asset
                and context.assets.get_metadata_tag(asset, "Snow004Source") == checksum):
            raise RuntimeError(f"В проекте отсутствует подтверждённая карта Snow 004: {role}.")
        textures[role] = asset
    return textures


def fresh_material(context, textures):
    asset = context.assets.load_asset(MATERIAL) if context.assets.does_asset_exist(MATERIAL) else None
    if asset and context.assets.get_metadata_tag(asset, "PereulkiFreshPaving") == MATERIAL_REVISION:
        return asset
    if not asset:
        asset = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            "M_Snow004_FreshPaving", ROOT, unreal.Material, unreal.MaterialFactoryNew())
    if not asset:
        raise RuntimeError("Не удалось создать материал свежего снега.")
    asset.set_editor_property("blend_mode", unreal.BlendMode.BLEND_OPAQUE)
    asset.set_editor_property("tangent_space_normal", False)
    ED.delete_all_material_expressions(asset)
    graph = Graph(asset, defer_outputs=True)
    world = graph.node("WorldPosition")
    face = graph.transform(graph.node("Constant3Vector", constant=unreal.LinearColor(0, 0, 1, 1)), "TANGENT", "WORLD")
    tint = (graph.node("VertexColor"), "R")
    samples = {}
    for axis, plane in (("X", "P.yz"), ("Y", "P.xz"), ("Z", "P.xy")):
        coordinates = graph.custom(f"Проекция Snow 004 {axis}", 2, f"""
            float2 q = {plane};
            q = float2(.928*q.x-.373*q.y, .373*q.x+.928*q.y);
            q += float2(9*sin(q.y*.0107+q.x*.005), 7*cos(q.x*.0083-q.y*.0035));
            return q / 147.0;
        """, P=world)
        samples[axis] = {role: graph.tex(f"Snow004_{role}{axis}", texture, coordinates,
                                       getattr(unreal.MaterialSamplerType, "SAMPLERTYPE_" + ROLES[role]))
                         for role, texture in textures.items()}
    grain_uv = graph.custom("Мелкий рельеф Snow 004", 2, """
        float2 p = P.xy + P.z * float2(.42,.55);
        return float2(.81*p.x+.587*p.y, -.587*p.x+.81*p.y) / 37.0;
    """, P=world)
    grain = graph.tex("Snow004_GrainNormal", textures["NormalDX"], grain_uv, unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)

    prefix = """
        float3 N = normalize(N0);
        float3 W = pow(abs(N), 5.0);
        W /= max(W.x+W.y+W.z, .0001);
    """
    for role, output, size, channel, shader in (
        ("Color", "BASE_COLOR", 3, "RGB", """
            float3 S = X*W.x+Y*W.y+Z*W.z;
            float L = dot(S, float3(.2126,.7152,.0722));
            float3 whiteSnow = 1.0 - (1.0 - lerp(L.xxx, S, .14)) * .64;
            return saturate(whiteSnow * lerp(.94, 1.01, Lip));
        """),
        ("Roughness", "ROUGHNESS", 1, "R", "return lerp(.79,.98,saturate(X*W.x+Y*W.y+Z*W.z));"),
        ("NormalDX", "NORMAL", 3, "RGB", """
            float2 U = float2(.928,.373), V = float2(.373,-.928);
            float3 dX = float3(0, dot(X.xy,U), dot(X.xy,V));
            float3 dY = float3(dot(Y.xy,U), 0, dot(Y.xy,V));
            float3 dZ = float3(dot(Z.xy,U), dot(Z.xy,V), 0);
            float3 D = dX*W.x+dY*W.y+dZ*W.z;
            float3 GrainDirection = float3(dot(Grain.xy,float2(.81,-.587)), dot(Grain.xy,float2(-.587,-.81)), 0);
            D = .35*D + .29*W.z*GrainDirection;
            float3 SoftTop = normalize(lerp(N, float3(0,0,1), .74*smoothstep(.42,.91,N.z)));
            return normalize(SoftTop + D - SoftTop*dot(D,SoftTop));
        """),
    ):
        channels = {axis: (maps[role], channel) for axis, maps in samples.items()}
        if role == "Color":
            channels["Lip"] = tint
        if role == "NormalDX":
            channels["Grain"] = (grain, "RGB")
        graph.output(graph.custom(output, size, prefix + shader, N0=face, **channels), output)
    graph.output(graph.node("Constant", r=.21), "SPECULAR")
    graph.connect_outputs()
    ED.recompile_material(asset)
    context.assets.set_metadata_tag(asset, "PereulkiFreshPaving", MATERIAL_REVISION)
    if not context.assets.save_loaded_asset(asset, False):
        raise RuntimeError("Не удалось сохранить материал свежего снега.")
    return asset


def protected_state(context):
    actors, bindings, lights = snapshot(context, omit_tag=TAG)
    return {"actors": len(actors), "transforms_and_meshes": hash_manifest(actors),
            "materials": hash_manifest(bindings), "lighting": hash_manifest(lights)}


def named_tiles(context):
    result = {}
    for actor in context.actors.get_all_level_actors():
        if actor.actor_has_tag(TAG):
            name = actor.get_actor_label()
            if name in result:
                raise RuntimeError(f"Дублируется участок {name}.")
            result[name] = actor
    return result


def tile_name(entry):
    return "Свежий снег на покрытиях " + tile_label(*entry["tile"])


def apply(context, directory, manifest, textures):
    _, original, destinations = inputs(context)
    if original["source_scene_sha256"] != manifest["source_scene_sha256"]:
        raise RuntimeError("Геометрия подготовлена для другой версии карты.")
    protected = protected_state(context)
    num_slots = {kind: sum(item[2] == kind for item in destinations.values()) for kind in ("road", "walk", "lawn")}
    context.assets.make_directory(ROOT)
    material = fresh_material(context, textures)
    existing = named_tiles(context)
    labels = {tile_name(entry) for entry in manifest["tiles"]}
    if existing.keys() - labels:
        raise RuntimeError("Одноимённый слой содержит участки из другого расчёта.")
    reports = {}
    for i, entry in enumerate(manifest["tiles"], 1):
        with gzip.open(directory / entry["file"], "rt", encoding="utf-8") as file:
            geometry = json.load(file)
        if len(geometry["triangles"]) != entry["triangles"] or len(geometry["points"]) != entry["vertices"]:
            raise RuntimeError(f"Неполная геометрия {entry['file']}.")
        leaf = tile_label(*entry["tile"])
        mesh = asset_for_tile(context, f"{ROOT}/SM_FreshSnow_{leaf}", geometry, hash_manifest(geometry), material)
        label = tile_name(entry)
        actor = existing.get(label)
        location = [value * 100 for value in entry["origin"]]
        if actor is None:
            actor = context.actors.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(*location), unreal.Rotator())
            actor.set_actor_label(label)
            actor.set_folder_path("Зима/Свежий снег на дорогах и тротуарах")
            actor.set_editor_property("tags", [TAG])
        part = actor.get_component_by_class(unreal.StaticMeshComponent)
        part.modify()
        part.set_static_mesh(mesh)
        part.set_material(0, material)
        part.set_collision_profile_name("NoCollision")
        part.set_editor_property("generate_overlap_events", False)
        part.set_editor_property("can_ever_affect_navigation", False)
        part.set_editor_property("affect_distance_field_lighting", False)
        part.set_editor_property("receives_decals", False)
        part.set_cast_shadow(False)
        reports[label] = {"mesh": mesh.get_path_name(), "transform": transform_values(actor.get_actor_transform()),
                          "location": location, "triangles": entry["triangles"]}
        if i % 20 == 0:
            unreal.log(f"PEREULKI_FRESH_PAVING {i}/{len(labels)}")
    if protected_state(context) != protected:
        raise RuntimeError("Изменился исходный объект, материал или источник света.")
    if not context.levels.save_current_level():
        raise RuntimeError("Не удалось сохранить Street.umap.")
    emit(context.report_dir / "Applied.json", {"status": "applied", "geometry": manifest, "protected": protected,
                                               "original_slots": num_slots, "counts": {"tiles": len(reports)},
                                               "meshes": reports, "material": material.get_path_name()})


def verify(context, textures):
    report = read_json(context.report_dir / "Applied.json")
    if protected_state(context) != report["protected"]:
        raise RuntimeError("Сохранённая карта отличается от исходной вне нового слоя.")
    material = context.assets.load_asset(MATERIAL)
    used = {node.get_editor_property("texture").get_path_name() for node in ED.get_material_expressions(material)
            if isinstance(node, unreal.MaterialExpressionTextureSampleParameter2D)}
    if used != {asset.get_path_name() for asset in textures.values()}:
        raise RuntimeError("В новом материале должны использоваться только три карты Snow 004.")
    tiles = named_tiles(context)
    if tiles.keys() != report["meshes"].keys():
        raise RuntimeError("В сохранённой карте есть пропуски или дубли участков.")
    for label, saved in report["meshes"].items():
        actor = tiles[label]
        part = actor.get_component_by_class(unreal.StaticMeshComponent)
        point = actor.get_actor_location()
        if (dist((point.x, point.y, point.z), saved["location"]) > .01
                or part.get_editor_property("static_mesh").get_path_name() != saved["mesh"]
                or part.get_material(0) != material or part.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION):
            raise RuntimeError(f"Не совпала сохранённая кромка или материал у {label}.")
    emit(context.report_dir / "Verified.json", {**report, "status": "verified", "textures": sorted(used)})
    unreal.log(f"PEREULKI_FRESH_PAVING VERIFIED {len(tiles)} tiles, {report['protected']['actors']} actors preserved")


def main():
    context = setup()
    context.report_dir = context.project / "Saved" / "FreshPavingSnow"
    context.report_dir.mkdir(exist_ok=True)
    textures = snow004(context)
    if os.environ.get("PEREULKI_FRESH_PAVING_VERIFY") == "1":
        verify(context, textures)
    else:
        directory = Path(os.environ.get("PEREULKI_FRESH_PAVING_GEOMETRY",
                                        context.project / "Transfer" / "FreshPavingSnow"))
        apply(context, directory, read_json(directory / "Manifest.json"), textures)
        unreal.log("PEREULKI_FRESH_PAVING APPLIED")


if __name__ == "__main__":
    main()
