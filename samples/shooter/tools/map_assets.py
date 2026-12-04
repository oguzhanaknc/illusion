"""Prepares the shooter's real assets on the owner's machine (ADR 0069): the files of assets/mapping.json.

The mapping names files of the pack folder assets/external (git-ignored) that replace placeholders; the game
module uses each one that is there and keeps the placeholder of the others. This script

  1. copies the owner's packs from the override folder (`--override`, or the environment variable
     ILLUSION_ASSET_OVERRIDE), laid out as `<override>/shooter/<path in assets/external>`, into the pack
     folder; files that are already there with the same size and contents are left alone;
  2. writes the files the mapping describes instead of naming: each graph with `clips` (the placeholder graph
     with the clips of the states it names, and its layers combined as `blends` says; a state whose clip file
     is missing keeps its placeholder clips)
     and each props entry with `items` (a scene of a "Mapped Props" root with one Entity per item whose model
     is there), and the `material` of each model with `materialFrom` (the model's own glTF material with its
     base colour scaled, its images copied out of the .glb next to it);
  3. prints which entries of the mapping are there and which keep their placeholders.

Nothing it copies or writes is committed. Run it from anywhere, with the Python standard library only:

    python samples/shooter/tools/map_assets.py [--override DIR] [--check]
"""

import argparse
import filecmp
import struct
import json
import math
import os
import shutil
import sys
from pathlib import Path
from typing import Callable, Optional

TOOLS = Path(__file__).resolve().parent
PROJECT = TOOLS.parent
OVERRIDE_VARIABLE = "ILLUSION_ASSET_OVERRIDE"
PACK = "shooter"
EXTERNAL = "assets:/external/"
PROPS_ROOT = "Mapped Props"
FORMAT = "shooter.mapping"


class MappingError(ValueError):
    """A problem of mapping.json, with the JSON path of the value."""


def check_relative(path, where):
    """Returns @p path when it is a relative path inside its folder (a `#fragment` is not checked)."""
    file = path.split("#")[0] if isinstance(path, str) else None
    parts = file.split("/") if file else []
    if not parts or "\\" in file or ":" in file or any(p in ("", ".", "..") for p in parts):
        raise MappingError(f"{where}: expected a relative path inside its folder")
    return path


def load_mapping(path):
    """Reads mapping.json; raises MappingError naming the first problem of what this script uses."""
    document = json.loads(Path(path).read_text(encoding="utf-8"))
    if not isinstance(document, dict) or document.get("format") != FORMAT or document.get("version") != 1:
        raise MappingError(f'/format, /version: expected "{FORMAT}" version 1')
    for key in ("models", "materials", "graphs", "sockets", "props"):
        if not isinstance(document.get(key, []), list):
            raise MappingError(f"/{key}: expected an array")
    for index, graph in enumerate(document.get("graphs", [])):
        where = f"/graphs/{index}"
        check_relative(graph.get("placeholder"), where + "/placeholder")
        check_relative(graph.get("asset"), where + "/asset")
        blends = graph.get("blends", {})
        if not isinstance(blends, dict) or any(b not in ("Override", "Additive") for b in blends.values()):
            raise MappingError(where + "/blends: expected an object of layers, \"Override\" or \"Additive\"")
        clips = graph.get("clips", {})
        if not isinstance(clips, dict):
            raise MappingError(where + "/clips: expected an object of states, \"layer/state\"")
        for state, clip in clips.items():
            if state.count("/") != 1:
                raise MappingError(f"{where}/clips/{state}: expected a state as \"layer/state\"")
            for i, one in enumerate(clip if isinstance(clip, list) else [clip]):
                check_relative(one, f"{where}/clips/{state}" + (f"/{i}" if isinstance(clip, list) else ""))
    for index, model in enumerate(document.get("models", [])):
        where = f"/models/{index}"
        check_relative(model.get("asset"), where + "/asset")
        if "materialFrom" in model:
            check_relative(model.get("material"), where + "/material")
            options = model["materialFrom"]
            scale = options.get("baseColorScale", 1.0) if isinstance(options, dict) else None
            if not isinstance(scale, (int, float)) or not 0 < scale <= 16:
                raise MappingError(where + "/materialFrom/baseColorScale: expected a number above 0, at most 16")
    for index, props in enumerate(document.get("props", [])):
        where = f"/props/{index}"
        check_relative(props.get("scene"), where + "/scene")
        check_relative(props.get("asset"), where + "/asset")
        for i, item in enumerate(props.get("items", [])):
            if not isinstance(item.get("name"), str) or not item["name"]:
                raise MappingError(f"{where}/items/{i}/name: expected a name")
            check_relative(item.get("model"), f"{where}/items/{i}/model")
            for key, size in (("position", 3), ("rotation", 3)):
                value = item.get(key, [0, 0, 0])
                if not isinstance(value, list) or len(value) != size or not all(
                        isinstance(v, (int, float)) and math.isfinite(v) for v in value):
                    raise MappingError(f"{where}/items/{i}/{key}: expected {size} numbers")
            if not isinstance(item.get("scale", 1.0), (int, float)) or not item.get("scale", 1.0) > 0:
                raise MappingError(f"{where}/items/{i}/scale: expected a positive number")
    return document


def copy_override(override: Path, external: Path, log: Callable[[str], None] = print) -> int:
    """Copies every file of `<override>/shooter` into @p external unless it is there with the same contents;
    returns how many were copied."""
    source = override / PACK
    copied = 0
    if not source.is_dir():
        log(f"no {source}: nothing to copy")
        return 0
    for file in sorted(source.rglob("*")):
        if not file.is_file():
            continue
        target = external / file.relative_to(source)
        if target.is_file() and filecmp.cmp(file, target, shallow=False):
            continue
        target.parent.mkdir(parents=True, exist_ok=True)
        temporary = target.with_name(target.name + ".partial")
        shutil.copyfile(file, temporary)
        os.replace(temporary, target)
        log(f"copied {file.relative_to(source).as_posix()}")
        copied += 1
    return copied


def there(external: Path, path: str) -> bool:
    return (external / path.split("#")[0]).is_file()


def clip_list(state):
    """The clips of a graph state, in the order of its blend points."""
    for kind in ("blend1d", "blend2d"):
        if kind in state:
            return [point["clip"] for point in state[kind]["points"]]
    return [state["clip"]] if "clip" in state else []


def set_clips(state, clips):
    for kind in ("blend1d", "blend2d"):
        if kind in state:
            for point, clip in zip(state[kind]["points"], clips):
                point["clip"] = clip
            return
    state["clip"] = clips[0]


def mapped_graph(placeholder, clips, external: Path, log: Callable[[str], None] = print, blends=None):
    """The graph @p placeholder (a parsed .animgraph) with @p clips (`layer/state` to a clip or a list of
    clips, relative to @p external) in its states; a state whose clip files are not all there keeps its own.
    @p blends (layer to "Override" or "Additive") changes how layers combine once any state took a clip: the
    pack's clips hold no weapon, so the mapped graphs replace the upper body with the placeholder's hold pose."""
    graph = json.loads(json.dumps(placeholder))
    layers = {layer["name"]: layer for layer in graph["layers"]}
    for name in blends or {}:
        if name not in layers:
            raise MappingError(f"blends/{name}: the graph has no such layer")
    mapped = False
    states = {f"{layer['name']}/{state['name']}": state for layer in graph["layers"] for state in layer["states"]}
    for name, clip in clips.items():
        state = states.get(name)
        if state is None:
            raise MappingError(f"clips/{name}: the graph has no such state")
        wanted = clip if isinstance(clip, list) else [clip]
        current = clip_list(state)
        if len(wanted) != len(current):
            raise MappingError(f"clips/{name}: the state plays {len(current)} clips, not {len(wanted)}")
        missing = [one for one in wanted if not there(external, one)]
        if missing:
            log(f"  {name} keeps its placeholder clips: {', '.join(m.split('#')[0] for m in missing)} missing")
            continue
        set_clips(state, [EXTERNAL + one for one in wanted])
        mapped = True
    for name, blend in (blends or {}).items():
        if mapped:
            layers[name]["blend"] = blend
    return graph


def quaternion(degrees):
    """[x, y, z, w] of the rotation of the Euler angles @p degrees about x, y and z, as glm's quat(vec3)."""
    hx, hy, hz = (math.radians(d) / 2.0 for d in degrees)
    cx, cy, cz = math.cos(hx), math.cos(hy), math.cos(hz)
    sx, sy, sz = math.sin(hx), math.sin(hy), math.sin(hz)
    return [sx * cy * cz - cx * sy * sz, cx * sy * cz + sx * cy * sz, cx * cy * sz - sx * sy * cz,
            cx * cy * cz + sx * sy * sz]


def entity_id(index: int) -> str:
    return f"6d617070{index:08x}"


MESH_RENDERER_TYPES = {"illusion.Hierarchy": 1, "illusion.LocalTransform": 1, "illusion.MeshRenderer": 1,
                       "illusion.Name": 1, "illusion.Transform": 1}


def props_scene(items, external: Path):
    """A scene of a "Mapped Props" root at the origin and a child per item of @p items whose model is there."""
    identity = {"position": [0.0, 0.0, 0.0], "rotation": [0.0, 0.0, 0.0, 1.0], "scale": [1.0, 1.0, 1.0]}
    entities = [{"id": entity_id(1), "components": {"illusion.Name": {"value": PROPS_ROOT},
                                                     "illusion.Transform": identity}}]
    for item in items:
        if not there(external, item["model"]):
            continue
        scale = float(item.get("scale", 1.0))
        placement = {"position": [float(v) for v in item.get("position", [0, 0, 0])],
                     "rotation": quaternion(item.get("rotation", [0, 0, 0])), "scale": [scale, scale, scale]}
        entities.append({"id": entity_id(len(entities) + 1), "components": {
            "illusion.Name": {"value": item["name"]},
            "illusion.Hierarchy": {"parent": entity_id(1), "order": len(entities) - 1},
            "illusion.LocalTransform": placement,
            "illusion.Transform": placement,
            "illusion.MeshRenderer": {"mesh": f"{EXTERNAL}{item['model']}#mesh/{int(item.get('mesh', 0))}",
                                      "submesh": int(item.get("submesh", 0)), "material": "", "layers": 1,
                                      "castShadows": True, "visible": True, "lodBias": 1.0, "decalLayers": 1}}})
    return {"format": "illusion.scene", "version": 2, "types": MESH_RENDERER_TYPES, "settings": {},
            "entities": entities}


TEXTURE_SLOTS = (("baseColor", ("pbrMetallicRoughness", "baseColorTexture")),
                 ("metallicRoughness", ("pbrMetallicRoughness", "metallicRoughnessTexture")),
                 ("normal", ("normalTexture",)), ("occlusion", ("occlusionTexture",)),
                 ("emissive", ("emissiveTexture",)))
IMAGE_EXTENSIONS = {"image/png": ".png", "image/jpeg": ".jpg"}


def read_glb(path: Path):
    """The JSON and the binary chunk of the .glb at @p path; MappingError if it is not one."""
    data = path.read_bytes()
    if len(data) < 20 or data[:4] != b"glTF":
        raise MappingError(f"{path.name}: not a .glb")
    json_length = struct.unpack_from("<I", data, 12)[0]
    document = json.loads(data[20:20 + json_length])
    binary = data[20 + json_length + 8:] if len(data) > 20 + json_length + 8 else b""
    return document, binary


def model_material(entry, external: Path):
    """The .material of a model entry with `materialFrom`: its glTF material `material` (default 0) with the base
    colour scaled by `baseColorScale` (default 1), every texture an image copied out of the .glb as
    `<material without extension>_<image>.<ext>`. Returns None when the model is not there."""
    source = external / entry["asset"]
    if not source.is_file():
        return None
    options = entry["materialFrom"]
    document, binary = read_glb(source)
    materials = document.get("materials", [])
    index = int(options.get("material", 0))
    if not 0 <= index < len(materials):
        raise MappingError(f"{entry['asset']}: has no material {index}")
    gltf = materials[index]
    target = Path(entry["material"])
    textures = {}
    for slot, keys in TEXTURE_SLOTS:
        info = gltf
        for key in keys:
            info = info.get(key, {}) if isinstance(info, dict) else {}
        if "index" not in info:
            textures[slot] = ""
            continue
        image_index = document["textures"][info["index"]]["source"]
        image = document["images"][image_index]
        view = document["bufferViews"][image["bufferView"]]
        start = view.get("byteOffset", 0)
        name = f"{target.stem}_{image_index}{IMAGE_EXTENSIONS.get(image.get('mimeType'), '.png')}"
        path = external / target.parent / name
        path.parent.mkdir(parents=True, exist_ok=True)
        payload = binary[start:start + view["byteLength"]]
        if not path.is_file() or path.read_bytes() != payload:
            path.write_bytes(payload)
        textures[slot] = f"{EXTERNAL}{(target.parent / name).as_posix()}"
    pbr = gltf.get("pbrMetallicRoughness", {})
    scale = float(options.get("baseColorScale", 1.0))
    factor = [float(v) for v in pbr.get("baseColorFactor", [1.0, 1.0, 1.0, 1.0])]
    no_texture = {"image": -1, "wrapU": "Repeat", "wrapV": "Repeat"}
    return {"format": "illusion.material", "version": 1, "material": {
        "name": gltf.get("name", target.stem),
        "baseColorFactor": [round(v * scale, 6) for v in factor[:3]] + [factor[3]],
        "metallicFactor": float(pbr.get("metallicFactor", 1.0)),
        "roughnessFactor": float(pbr.get("roughnessFactor", 1.0)),
        "emissiveFactor": [float(v) for v in gltf.get("emissiveFactor", [0.0, 0.0, 0.0])],
        "normalScale": float(gltf.get("normalTexture", {}).get("scale", 1.0)),
        "occlusionStrength": float(gltf.get("occlusionTexture", {}).get("strength", 1.0)),
        "alphaCutoff": float(gltf.get("alphaCutoff", 0.5)), "alphaMode": gltf.get("alphaMode", "OPAQUE").title(),
        "doubleSided": bool(gltf.get("doubleSided", False)), "windSway": 0.0, "windFlutter": 0.0,
        "diffuseTransmission": 0.0, "diffuseTransmissionColor": [1.0, 1.0, 1.0],
        "baseColorTexture": no_texture, "metallicRoughnessTexture": no_texture, "normalTexture": no_texture,
        "occlusionTexture": no_texture, "emissiveTexture": no_texture}, "textures": textures}


def write_json(path: Path, document) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(document, indent=2) + "\n", encoding="utf-8", newline="\n")


def prepare(assets: Path, mapping, check: bool = False, log: Callable[[str], None] = print) -> dict:
    """Writes the graphs and props scenes of @p mapping into assets/external (unless @p check) and returns
    which entries are there: {"present": [...], "missing": [...]} of "<list>/<index> <asset>"."""
    external = assets / "external"
    report = {"present": [], "missing": []}
    for graph in mapping.get("graphs", []):
        if "clips" in graph and not check:
            log(f"graph {graph['asset']}:")
            placeholder = json.loads((assets / graph["placeholder"]).read_text(encoding="utf-8"))
            mapped = mapped_graph(placeholder, graph["clips"], external, log, graph.get("blends"))
            if mapped != placeholder:
                write_json(external / graph["asset"], mapped)
            elif (external / graph["asset"]).is_file():
                (external / graph["asset"]).unlink()
    for props in mapping.get("props", []):
        if "items" in props and not check:
            scene = props_scene(props["items"], external)
            if len(scene["entities"]) > 1:
                write_json(external / props["asset"], scene)
            elif (external / props["asset"]).is_file():
                (external / props["asset"]).unlink()
    for model in mapping.get("models", []):
        if "materialFrom" in model and not check:
            material = model_material(model, external)
            if material is not None:
                write_json(external / model["material"], material)
    for key in ("models", "materials", "graphs", "sockets", "props"):
        for index, entry in enumerate(mapping.get(key, [])):
            asset = entry.get("asset", "")
            report["present" if there(external, asset) else "missing"].append(f"{key}/{index} {asset}")
    return report


def main(argv: Optional[list] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--mapping", type=Path, default=PROJECT / "assets" / "mapping.json")
    parser.add_argument("--override", type=Path,
                        help=f"folder of your own packs, <override>/{PACK}/<path> (default: ${OVERRIDE_VARIABLE})")
    parser.add_argument("--check", action="store_true", help="copy and write nothing; only report")
    arguments = parser.parse_args(argv)
    try:
        mapping = load_mapping(arguments.mapping)
    except (OSError, ValueError) as error:
        print(f"error: {arguments.mapping}: {error}", file=sys.stderr)
        return 2
    assets = arguments.mapping.resolve().parent
    override = arguments.override or (Path(os.environ[OVERRIDE_VARIABLE]) if os.environ.get(OVERRIDE_VARIABLE)
                                      else None)
    if override is not None and not arguments.check:
        copy_override(override, assets / "external")
    try:
        report = prepare(assets, mapping, arguments.check)
    except MappingError as error:
        print(f"error: {arguments.mapping}: {error}", file=sys.stderr)
        return 2
    for line in report["present"]:
        print(f"mapped:      {line}")
    for line in report["missing"]:
        print(f"placeholder: {line}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
