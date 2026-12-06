"""Уточняет кромки Snow 004 и выключает листья на существующих лиственных деревьях."""

from collections import Counter
import gzip
import json
from math import dist
import os
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from courtyard5 import emit, hash_manifest, setup, snapshot
from fresh_paving_snow import ED, Graph, MATERIAL, snow004
from street_no_grass import valid_mask
from street_snow import asset_for_tile, tile_label
from transfer_format import read_json


TAG = "Pereulki.StreetSnow.EdgeRefinement"
ROOT = "/Game/Pereulki/StreetSnow/EdgeRefinement"
MASK = ROOT + "/M_HiddenDeciduousLeaves"
GROVE_SOURCE = "/Game/Pereulki/Materials/Unity/MI_Backdrop_aa419b11fbcc"
GROVE_MASTER = ROOT + "/M_WinterGrove"
GROVE_MASK = ROOT + "/MI_WinterGrove"
LEAVES = {
    "MI_ModelLeaves_6759eb0f0d45793479be853e99669794_210_17c8569346c5",
    "MI_deciduous_a338ac5160",
}
MESHPREFIX = "SM_NaturalBroadleaf_"


def existing_material(context):
    textures = snow004(context)
    material = context.assets.load_asset(MATERIAL) if context.assets.does_asset_exist(MATERIAL) else None
    if not material:
        raise RuntimeError(f"В проекте отсутствует материал существующего слоя Snow 004: {MATERIAL}.")
    samples = [node.get_editor_property("texture") for node in ED.get_material_expressions(material)
               if isinstance(node, unreal.MaterialExpressionTextureSampleParameter2D)]
    if {asset.get_path_name() for asset in samples} != {asset.get_path_name() for asset in textures.values()}:
        raise RuntimeError("Материал на кромках должен использовать только исходные карты Snow 004.")
    return material, sorted({asset.get_path_name() for asset in samples})


def leaf_mask(context):
    if context.assets.does_asset_exist(MASK):
        asset = context.assets.load_asset(MASK)
    else:
        asset = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            "M_HiddenDeciduousLeaves", ROOT, unreal.Material, unreal.MaterialFactoryNew())
        if not asset:
            raise RuntimeError("Не удалось создать маску листьев.")
        asset.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
        asset.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
        opacity = ED.create_material_expression(asset, unreal.MaterialExpressionConstant, -320, 0)
        opacity.set_editor_property("r", 0)
        if not ED.connect_material_property(opacity, "", unreal.MaterialProperty.MP_OPACITY_MASK):
            raise RuntimeError("Не удалось подключить маску листьев.")
        ED.set_base_material_usage(asset, unreal.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES, True)
        ED.recompile_material(asset)
        if not context.assets.save_loaded_asset(asset, False):
            raise RuntimeError("Не удалось сохранить маску листьев.")
    if not valid_mask(asset):
        raise RuntimeError(f"У материала {MASK} неверная маска прозрачности.")
    return asset


def grove_mask(context):
    """Отдельная маска для собранных вдали крон, стволов, хвои и кустов."""
    source = context.assets.load_asset(GROVE_SOURCE)
    parent = source.get_editor_property("parent")
    master = context.assets.load_asset(GROVE_MASTER) if context.assets.does_asset_exist(GROVE_MASTER) else None
    if not master:
        master = context.assets.duplicate_asset(parent.get_path_name(), GROVE_MASTER)
        if not master:
            raise RuntimeError("Не удалось сохранить отдельный материал для дальних лиственных крон.")
        master.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
        graph = Graph(master, defer_outputs=True)
        color = graph.node("VertexColor")
        world = graph.node("WorldPosition")
        opacity = graph.custom("Листва дальних деревьев по исходному цвету вершин", 1, """
            float autumn = step(.24, C.r) * step(.06, C.r-C.g);
            return 1.0 - autumn * step(138.0, P.z);
        """, C=color, P=world)
        graph.output(opacity, "OPACITY_MASK")
        graph.connect_outputs()
        ED.recompile_material(master)
        if not context.assets.save_loaded_asset(master, False):
            raise RuntimeError("Не удалось сохранить маску дальних крон.")
    if (master.get_editor_property("blend_mode") != unreal.BlendMode.BLEND_MASKED
            or not ED.get_material_property_input_node(master, unreal.MaterialProperty.MP_OPACITY_MASK)):
        raise RuntimeError("В материале дальних крон отсутствует маска листьев.")
    variant = context.assets.load_asset(GROVE_MASK) if context.assets.does_asset_exist(GROVE_MASK) else None
    if not variant:
        variant = context.assets.duplicate_asset(source.get_path_name(), GROVE_MASK)
        if not variant:
            raise RuntimeError("Не удалось сохранить экземпляр маски дальних крон.")
        ED.set_material_instance_parent(variant, master)
        ED.update_material_instance(variant)
        if not context.assets.save_loaded_asset(variant, False):
            raise RuntimeError("Не удалось применить маску дальних крон.")
    if variant.get_editor_property("parent") != master:
        raise RuntimeError("У партии дальних крон неверный материал.")
    return variant



def placements(context):
    return {actor.get_actor_label(): actor for actor in context.actors.get_all_level_actors()
            if actor.actor_has_tag(TAG)}


def protected(context, leaf_keys):
    actors, bindings, lighting = snapshot(context, omit_tag=TAG)
    for name in leaf_keys:
        del bindings[name]
    return {"actors": len(actors), "meshes_and_transforms": hash_manifest(actors),
            "materials_except_leaf_slots": hash_manifest(bindings), "lighting": hash_manifest(lighting)}


def leaf_sections(context):
    sections = {}
    counts = Counter()
    for actor in context.actors.get_all_level_actors():
        for part in actor.get_components_by_class(unreal.StaticMeshComponent):
            mesh = part.get_editor_property("static_mesh")
            if not mesh:
                continue
            slots = [part.get_material(slot) for slot in range(part.get_num_materials())]
            if mesh.get_name().startswith(("SM_5319_Grove_", "SM_8411_Grove_")):
                allowed = {GROVE_SOURCE, GROVE_MASK}
                if len(slots) != 1 or not slots[0] or slots[0].get_path_name().partition(".")[0] not in allowed:
                    raise RuntimeError(f"У {mesh.get_name()} неверный материал дальних крон.")
                key = f"{actor.get_name()}/{part.get_name()}:0"
                sections[key] = (part, 0, GROVE_MASK)
                counts["grove_meshes"] += 1
                continue
            if not mesh.get_name().startswith(MESHPREFIX):
                continue

            leaves = [slot for slot, material in enumerate(slots)
                      if material and (material.get_name() in LEAVES or
                                       material.get_path_name().partition(".")[0] == MASK)]
            if (len(leaves) != 1
                    or not any(material and material.get_name().startswith("MI_ModelBranches_") for material in slots)
                    or not any(material and material.get_name().startswith("MI_ModelTrunk_") for material in slots)):
                raise RuntimeError(f"У {mesh.get_name()} нельзя отдельно выключить листья.")
            slot = leaves[0]
            key = f"{actor.get_name()}/{part.get_name()}:{slot}"
            sections[key] = (part, slot, MASK)
            counts["components"] += 1
            counts["instances"] += (part.get_instance_count()
                                    if isinstance(part, unreal.InstancedStaticMeshComponent) else 1)
    if not sections or not counts["grove_meshes"]:
        raise RuntimeError("Не найдены исходные лиственные деревья.")
    return sections, dict(counts)


def tile_identity(entry):
    category = "Кромка Snow 004" if entry["kind"] == "Curb" else "Подход к дому №5 Snow 004"
    leaf = tile_label(*entry["tile"])
    return f"{category} {leaf}", f"{ROOT}/SM_{entry['kind']}_{leaf}"


def save_tiles(context, directory, entries, material):
    actors = placements(context)
    targets = {tile_identity(entry)[0] for entry in entries}
    if actors.keys() - targets:
        raise RuntimeError("В карте есть кромки из другого расчёта.")
    for i, entry in enumerate(entries, 1):
        label, name = tile_identity(entry)
        with gzip.open(directory / entry["file"], "rt", encoding="utf-8") as file:
            geometry = json.load(file)
        if len(geometry["triangles"]) != entry["triangles"] or len(geometry["points"]) != entry["vertices"]:
            raise RuntimeError(f"Неполная геометрия кромок: {entry['file']}.")
        # Для боковины UV идут вдоль бордюра и по высоте. Мировой материал
        # использует положение поверхности, а корректная UV нужна при расчёте касательных.
        geometry["uv0"] = [
            (x, y) if shade[0] == 1. else ((x if abs(ny) >= abs(nx) else y), z)
            for (x, y, z), (nx, ny, _), shade in zip(geometry["points"], geometry["normals"], geometry["colors"])
        ]

        mesh = asset_for_tile(context, name, geometry, hash_manifest(geometry), material)
        actor = actors.get(label)
        point = unreal.Vector(*(value * 100 for value in entry["origin"]))
        if actor is None:
            actor = context.actors.spawn_actor_from_class(unreal.StaticMeshActor, point, unreal.Rotator())
            actor.set_actor_label(label)
            actor.set_folder_path("Зима/Кромки свежего снега")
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
        if i % 20 == 0:
            unreal.log(f"PEREULKI_SNOW_EDGES {i}/{len(entries)}")


def verify(context, report, material):
    leaves, counts = leaf_sections(context)
    if (leaves.keys() != set(report["leaf_sections"]) or counts != report["trees"]
            or protected(context, leaves) != report["protected"]):
        raise RuntimeError("Положение объекта или материал вне правки изменился.")
    for key, (part, slot, expected) in leaves.items():
        if part.get_material(slot).get_path_name().partition(".")[0] != expected:
            raise RuntimeError(f"Осенняя крона осталась видимой: {key}.")
    tiles = placements(context)
    entries = report["geometry"]["tiles"]
    if len(tiles) != len(entries):
        raise RuntimeError("В карте отсутствуют участки снежной кромки.")
    for entry in entries:
        label, name = tile_identity(entry)
        actor = tiles[label]
        part = actor.get_component_by_class(unreal.StaticMeshComponent)
        point = actor.get_actor_location()
        if (dist((point.x, point.y, point.z), [v*100 for v in entry["origin"]]) > .01
                or part.get_editor_property("static_mesh").get_path_name().partition(".")[0] != name
                or part.get_material(0) != material or part.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION
                or part.get_editor_property("receives_decals")):
            raise RuntimeError(f"У {label} неверная геометрия, материал или коллизия.")


def main():
    context = setup()
    reports = context.project / "Saved" / "FreshSnowEdges"
    reports.mkdir(exist_ok=True)
    material, textures = existing_material(context)
    if os.getenv("PEREULKI_SNOW_EDGES_VERIFY") == "1":
        report = read_json(reports / "Applied.json")
        verify(context, report, material)
        emit(reports / "Verified.json", report)
        unreal.log(f"PEREULKI_SNOW_EDGES VERIFIED {len(report['geometry']['tiles'])} meshes; {report['trees']}")
        return
    directory = Path(os.environ["PEREULKI_SNOW_EDGES_GEOMETRY"])
    manifest = read_json(directory / "Manifest.json")
    previous = read_json(context.project / "Saved" / "FreshPavingSnow" / "Verified.json")
    if manifest["source_scene_sha256"] != previous["geometry"]["source_scene_sha256"]:
        raise RuntimeError("Геометрия подготовлена для другой карты.")
    sections, trees = leaf_sections(context)
    baseline = protected(context, sections)
    context.assets.make_directory(ROOT)
    materials = {MASK: leaf_mask(context), GROVE_MASK: grove_mask(context)}
    for part, slot, mask in sections.values():
        part.modify()
        part.set_material(slot, materials[mask])
    save_tiles(context, directory, manifest["tiles"], material)
    report = {"geometry": manifest, "protected": baseline, "leaf_sections": sorted(sections), "trees": trees,
              "material": material.get_path_name(), "textures": textures}
    verify(context, report, material)
    if not context.levels.save_current_level():
        raise RuntimeError("Не удалось сохранить Street.umap.")
    emit(reports / "Applied.json", report)
    unreal.log("PEREULKI_SNOW_EDGES APPLIED")


if __name__ == "__main__":
    main()
