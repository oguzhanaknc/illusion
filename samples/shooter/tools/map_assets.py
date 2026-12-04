"""Prepares the shooter's real assets on the owner's machine (ADR 0069): the files of assets/mapping.json.

The mapping names files of the pack folder assets/external (git-ignored) that replace placeholders; the game
module uses each one that is there and keeps the placeholder of the others. This script

  1. copies the owner's packs from the override folder (`--override`, or the environment variable
     ILLUSION_ASSET_OVERRIDE), laid out as `<override>/shooter/<path in assets/external>`, into the pack
     folder; files that are already there with the same size and contents are left alone;
  2. writes the files the mapping describes instead of naming: each graph with `clips` (the placeholder graph
     with the clips of the states it names, and its layers combined as `blends` says; a state whose clip file
     is missing keeps its placeholder clips)
     and each props entry with `items` and `scatter` (a scene of a "Mapped Props" root with an Entity per
     primitive of every mesh node of each item whose model is there, placed by the node's matrix; `scatter`
     places `count` copies deterministically on the level's terrain; `modelMaterials` writes materials out of
     a model's glTF materials, such as leaves cut out instead of blended), the `material` of each model with
     `materialFrom` (the model's own glTF material with its base colour scaled, its images copied out of the
     .glb next to it), the `parts` of each model (a further skinned mesh of the model baked rigid in the space
     of a joint, with its material) and each `materials` entry with `textures` (a material of textures of the
     pack folder, such as fetched CC0 textures, and `values`);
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
            tint = options.get("baseColorTint", [1.0, 1.0, 1.0])
            if (not isinstance(tint, list) or len(tint) != 3 or
                    not all(isinstance(v, (int, float)) and 0 <= v <= 4 for v in tint)):
                raise MappingError(where + "/materialFrom/baseColorTint: expected three numbers from 0 to 4")
    for index, model in enumerate(document.get("models", [])):
        for i, part in enumerate(model.get("parts", [])):
            where = f"/models/{index}/parts/{i}"
            check_relative(part.get("asset"), where + "/asset")
            if not isinstance(part.get("joint"), str) or not part["joint"]:
                raise MappingError(where + "/joint: expected the name of a joint")
            if "materialFrom" in part:
                check_relative(part.get("material"), where + "/material")
    for index, entry in enumerate(document.get("materials", [])):
        for slot, path in entry.get("textures", {}).items():
            if slot not in dict(TEXTURE_SLOTS):
                raise MappingError(f"/materials/{index}/textures/{slot}: expected a texture slot such as baseColor")
            check_relative(path, f"/materials/{index}/textures/{slot}")
    for index, props in enumerate(document.get("props", [])):
        for i, scatter in enumerate(props.get("scatter", [])):
            where = f"/props/{index}/scatter/{i}"
            check_relative(scatter.get("model"), where + "/model")
            area = scatter.get("area")
            if not isinstance(area, list) or len(area) != 4 or not area[0] < area[2] or not area[1] < area[3]:
                raise MappingError(where + "/area: expected [x0, z0, x1, z1] with x0 < x1 and z0 < z1")
            if not isinstance(scatter.get("count"), int) or not 0 < scatter["count"] <= 2000:
                raise MappingError(where + "/count: expected a whole number from 1 to 2000")
            if not isinstance(scatter.get("name"), str) or not scatter["name"]:
                raise MappingError(where + "/name: expected a name")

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


TEXTURE_SLOTS = (("baseColor", ("pbrMetallicRoughness", "baseColorTexture")),
                 ("metallicRoughness", ("pbrMetallicRoughness", "metallicRoughnessTexture")),
                 ("normal", ("normalTexture",)), ("occlusion", ("occlusionTexture",)),
                 ("emissive", ("emissiveTexture",)))
IMAGE_EXTENSIONS = {"image/png": ".png", "image/jpeg": ".jpg"}
# Values of `materialFrom` that replace the glTF material's: alpha blending as a cut-out, wind, roughness.
MATERIAL_OVERRIDES = ("alphaMode", "alphaCutoff", "doubleSided", "roughnessFactor", "metallicFactor", "windSway",
                      "windFlutter", "diffuseTransmission", "normalScale", "occlusionStrength")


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
    colour scaled by `baseColorScale` (default 1) and per channel by `baseColorTint` (default white; a dye for a
    texture that has no colour of its own), every texture an image copied out of the .glb as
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
    tint = [float(v) for v in options.get("baseColorTint", [1.0, 1.0, 1.0])]
    no_texture = {"image": -1, "wrapU": "Repeat", "wrapV": "Repeat"}
    material = {"format": "illusion.material", "version": 1, "material": {
        "name": gltf.get("name", target.stem),
        "baseColorFactor": [round(v * scale * t, 6) for v, t in zip(factor[:3], tint)] + [factor[3]],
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
    material["material"].update({key: options[key] for key in MATERIAL_OVERRIDES if key in options})
    return material


COMPONENT_FORMATS = {5120: "b", 5121: "B", 5122: "h", 5123: "H", 5125: "I", 5126: "f"}
COMPONENT_COUNTS = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


class Model:
    """A parsed .glb or .gltf (with its .bin beside it): accessors, node matrices and the meshes of nodes."""

    def __init__(self, path: Path):
        if path.suffix.lower() == ".glb":
            self.document, self.binary = read_glb(path)
        else:
            self.document = json.loads(path.read_text(encoding="utf-8"))
            buffers = self.document.get("buffers", [])
            uri = buffers[0].get("uri", "") if buffers else ""
            self.binary = (path.parent / uri).read_bytes() if uri and not uri.startswith("data:") else b""
        self.path = path

    def accessor(self, index):
        """The rows of accessor @p index as tuples of numbers."""
        accessor = self.document["accessors"][index]
        view = self.document["bufferViews"][accessor["bufferView"]]
        fmt = COMPONENT_FORMATS[accessor["componentType"]]
        count = COMPONENT_COUNTS[accessor["type"]]
        size = struct.calcsize("<" + fmt) * count
        stride = view.get("byteStride", size)
        start = view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
        rows = [struct.unpack_from("<" + fmt * count, self.binary, start + k * stride) for k in range(accessor["count"])]
        if accessor.get("normalized"):
            top = float((1 << (8 * struct.calcsize("<" + fmt) - (fmt.islower()))) - 1)
            rows = [tuple(max(v / top, -1.0) for v in row) for row in rows]
        return rows

    def local_matrix(self, node):
        """The column-major 4 x 4 matrix of a glTF node."""
        if "matrix" in node:
            return [float(v) for v in node["matrix"]]
        return compose(node.get("translation", [0.0, 0.0, 0.0]), node.get("rotation", [0.0, 0.0, 0.0, 1.0]),
                       node.get("scale", [1.0, 1.0, 1.0]))

    def mesh_nodes(self):
        """(world matrix, mesh index) of every node that has a mesh, from the default scene's roots."""
        nodes = self.document.get("nodes", [])
        scenes = self.document.get("scenes", [])
        roots = scenes[self.document.get("scene", 0)]["nodes"] if scenes else list(range(len(nodes)))
        out, stack = [], [(root, IDENTITY) for root in reversed(roots)]
        while stack:
            index, parent = stack.pop()
            node = nodes[index]
            world = multiply(parent, self.local_matrix(node))
            if "mesh" in node:
                out.append((world, node["mesh"]))
            stack += [(child, world) for child in reversed(node.get("children", []))]
        return out


IDENTITY = [1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0]


def compose(translation, rotation, scale):
    """The column-major matrix of a translation, an [x, y, z, w] rotation and a scale."""
    x, y, z, w = rotation
    sx, sy, sz = scale
    return [(1 - 2 * (y * y + z * z)) * sx, 2 * (x * y + z * w) * sx, 2 * (x * z - y * w) * sx, 0.0,
            2 * (x * y - z * w) * sy, (1 - 2 * (x * x + z * z)) * sy, 2 * (y * z + x * w) * sy, 0.0,
            2 * (x * z + y * w) * sz, 2 * (y * z - x * w) * sz, (1 - 2 * (x * x + y * y)) * sz, 0.0,
            float(translation[0]), float(translation[1]), float(translation[2]), 1.0]


def multiply(a, b):
    """a * b of column-major 4 x 4 matrices."""
    return [sum(a[k * 4 + row] * b[col * 4 + k] for k in range(4)) for col in range(4) for row in range(4)]


def transform_point(m, p):
    return tuple(m[row] * p[0] + m[4 + row] * p[1] + m[8 + row] * p[2] + m[12 + row] for row in range(3))


def transform_direction(m, d):
    v = [m[row] * d[0] + m[4 + row] * d[1] + m[8 + row] * d[2] for row in range(3)]
    length = math.sqrt(sum(c * c for c in v)) or 1.0
    return tuple(c / length for c in v)


def decompose(m):
    """(translation, [x, y, z, w] rotation, scale) of a column-major matrix without shear."""
    scale = [math.sqrt(m[c * 4] ** 2 + m[c * 4 + 1] ** 2 + m[c * 4 + 2] ** 2) or 1.0 for c in range(3)]
    if (m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) +
            m[8] * (m[1] * m[6] - m[5] * m[2])) < 0.0:
        scale[0] = -scale[0]
    r = [[m[c * 4 + row] / scale[c] for c in range(3)] for row in range(3)]
    trace = r[0][0] + r[1][1] + r[2][2]
    if trace > 0.0:
        s = 0.5 / math.sqrt(trace + 1.0)
        q = [(r[2][1] - r[1][2]) * s, (r[0][2] - r[2][0]) * s, (r[1][0] - r[0][1]) * s, 0.25 / s]
    elif r[0][0] > r[1][1] and r[0][0] > r[2][2]:
        s = 2.0 * math.sqrt(1.0 + r[0][0] - r[1][1] - r[2][2])
        q = [0.25 * s, (r[0][1] + r[1][0]) / s, (r[0][2] + r[2][0]) / s, (r[2][1] - r[1][2]) / s]
    elif r[1][1] > r[2][2]:
        s = 2.0 * math.sqrt(1.0 + r[1][1] - r[0][0] - r[2][2])
        q = [(r[0][1] + r[1][0]) / s, 0.25 * s, (r[1][2] + r[2][1]) / s, (r[0][2] - r[2][0]) / s]
    else:
        s = 2.0 * math.sqrt(1.0 + r[2][2] - r[0][0] - r[1][1])
        q = [(r[0][2] + r[2][0]) / s, (r[1][2] + r[2][1]) / s, 0.25 * s, (r[1][0] - r[0][1]) / s]
    length = math.sqrt(sum(c * c for c in q))
    return [m[12], m[13], m[14]], [c / length for c in q], scale


def write_gltf(path: Path, primitives, name):
    """A .gltf and its .bin of one mesh: @p primitives are dicts of "POSITION", "NORMAL", optional "TANGENT" and
    "TEXCOORD_0" rows and "indices"."""
    blob, views, accessors, out = bytearray(), [], [], []

    def accessor(rows, fmt, component, kind, minmax=False):
        while len(blob) % 4:
            blob.append(0)
        offset = len(blob)
        for row in rows:
            blob.extend(struct.pack("<" + fmt, *(row if isinstance(row, tuple) else (row,))))
        views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(blob) - offset})
        entry = {"bufferView": len(views) - 1, "componentType": component, "count": len(rows), "type": kind}
        if minmax:
            entry["min"] = [min(r[i] for r in rows) for i in range(3)]
            entry["max"] = [max(r[i] for r in rows) for i in range(3)]
        accessors.append(entry)
        return len(accessors) - 1

    for primitive in primitives:
        attributes = {"POSITION": accessor(primitive["POSITION"], "3f", 5126, "VEC3", True),
                      "NORMAL": accessor(primitive["NORMAL"], "3f", 5126, "VEC3")}
        if primitive.get("TANGENT"):
            attributes["TANGENT"] = accessor(primitive["TANGENT"], "4f", 5126, "VEC4")
        if primitive.get("TEXCOORD_0"):
            attributes["TEXCOORD_0"] = accessor(primitive["TEXCOORD_0"], "2f", 5126, "VEC2")
        wide = len(primitive["POSITION"]) > 65535
        out.append({"attributes": attributes,
                    "indices": accessor(primitive["indices"], "I" if wide else "H", 5125 if wide else 5123, "SCALAR")})
    bin_path = path.with_suffix(".bin")
    document = {"asset": {"version": "2.0", "generator": "illusion shooter map_assets.py"}, "scene": 0,
                "scenes": [{"nodes": [0]}], "nodes": [{"name": name, "mesh": 0}],
                "meshes": [{"name": name, "primitives": out}],
                "buffers": [{"byteLength": len(blob), "uri": bin_path.name}], "bufferViews": views,
                "accessors": accessors}
    path.parent.mkdir(parents=True, exist_ok=True)
    bin_path.write_bytes(bytes(blob))
    path.write_text(json.dumps(document, separators=(",", ":")) + "\n", encoding="utf-8", newline="\n")


def bake_part(model_entry, part, external: Path) -> bool:
    """Writes the part `asset` of a model entry: mesh `sourceMesh` of the model, which is skinned, made rigid in
    the space of the joint `joint` of the model's skin (its inverse bind matrix applied), so that a child that
    follows the joint draws it where the skin would. Returns False when the model is not there."""
    source = external / model_entry["asset"]
    if not source.is_file():
        return False
    model = Model(source)
    meshes = model.document.get("meshes", [])
    index = int(part.get("sourceMesh", 0))
    if not 0 <= index < len(meshes):
        raise MappingError(f"{model_entry['asset']}: has no mesh {index}")
    skins = model.document.get("skins", [])
    skin_index = int(model_entry.get("skin", 0))
    if not 0 <= skin_index < len(skins):
        raise MappingError(f"{model_entry['asset']}: has no skin {skin_index}")
    skin = skins[skin_index]
    names = [model.document["nodes"][n].get("name", "") for n in skin["joints"]]
    if part["joint"] not in names:
        raise MappingError(f"{model_entry['asset']}: skin {skin_index} has no joint {part['joint']}")
    inverse = [float(v) for v in model.accessor(skin["inverseBindMatrices"])[names.index(part["joint"])]]
    primitives = []
    for primitive in meshes[index]["primitives"]:
        attributes = primitive["attributes"]
        positions = [transform_point(inverse, p) for p in model.accessor(attributes["POSITION"])]
        baked = {"POSITION": [tuple(round(c, 6) for c in p) for p in positions],
                 "NORMAL": [transform_direction(inverse, n) for n in model.accessor(attributes["NORMAL"])],
                 "indices": [i[0] for i in model.accessor(primitive["indices"])] if "indices" in primitive
                 else list(range(len(positions)))}
        if "TANGENT" in attributes:
            baked["TANGENT"] = [transform_direction(inverse, t[:3]) + (t[3],)
                                for t in model.accessor(attributes["TANGENT"])]
        if "TEXCOORD_0" in attributes:
            baked["TEXCOORD_0"] = model.accessor(attributes["TEXCOORD_0"])
        primitives.append(baked)
    write_gltf(external / part["asset"], primitives, Path(part["asset"]).stem)
    return True


def scatter_items(scatter):
    """The items of a `scatter` entry: `count` copies of `model` at deterministic places in `area` [x0, z0, x1,
    z1], at least `spacing` metres apart, outside every `avoid` rectangle, turned at random about +y, scaled
    within `scale` [low, high] and standing on the level's terrain (`terrain`: "outpost" or "facility", sunk
    by `sink` metres)."""
    import make_kit
    rng = make_kit.Rng(int(scatter.get("seed", 1)))
    x0, z0, x1, z1 = scatter["area"]
    low, high = scatter.get("scale", [1.0, 1.0])
    spacing = float(scatter.get("spacing", 0.0))
    terrain = {"outpost": make_kit.OUTPOST_TERRAIN, "facility": make_kit.FACILITY_TERRAIN}.get(scatter.get("terrain"))
    placed, items, tries = [], [], 0
    while len(items) < int(scatter["count"]) and tries < 200 * int(scatter["count"]):
        tries += 1
        x, z = rng.range(x0, x1), rng.range(z0, z1)
        yaw, size = rng.range(0.0, 360.0), rng.range(low, high)
        if any(a <= x <= c and b <= z <= d for a, b, c, d in scatter.get("avoid", [])):
            continue
        if any((x - px) ** 2 + (z - pz) ** 2 < spacing * spacing for px, pz in placed):
            continue
        placed.append((x, z))
        y = (terrain.height(x, z) if terrain else 0.0) - float(scatter.get("sink", 0.0))
        items.append(dict({k: v for k, v in scatter.items() if k in ("model", "materials", "lodBias", "shadows")},
                          name=f"{scatter['name']} {len(items)}", position=[round(x, 3), round(y, 3), round(z, 3)],
                          rotation=[0.0, round(yaw, 2), 0.0], scale=round(size, 3)))
    return items


def prop_entities(item, model: Model, root: str, first: int):
    """The Entities of one prop: a child of @p root per primitive of every mesh node of @p model, placed by the
    item and the node's world matrix; a material of the item's `materials` (by glTF material index) replaces
    the model's own, and its `lodBias` (by glTF material index) sets the renderer's, such as 0 for leaf cards that
    simplified levels of detail would strip."""
    scale = float(item.get("scale", 1.0))
    placement = compose(item.get("position", [0, 0, 0]), quaternion(item.get("rotation", [0, 0, 0])),
                        [scale, scale, scale])
    overrides = item.get("materials", {})
    biases = item.get("lodBias", {})
    entities = []
    nodes = model.mesh_nodes()
    for world, mesh in nodes:
        translation, rotation, size = decompose(multiply(placement, world))
        transform = {"position": [round(v, 5) for v in translation], "rotation": [round(v, 7) for v in rotation],
                     "scale": [round(v, 6) for v in size]}
        for submesh, primitive in enumerate(model.document["meshes"][mesh]["primitives"]):
            material = overrides.get(str(primitive.get("material", -1)), "")
            bias = float(biases.get(str(primitive.get("material", -1)), 1.0))
            label = item["name"] if not entities else f"{item['name']} {len(entities)}"
            entities.append({"id": entity_id(first + len(entities)), "components": {
                "illusion.Name": {"value": label},
                "illusion.Hierarchy": {"parent": root, "order": first + len(entities) - 2},
                "illusion.LocalTransform": transform,
                "illusion.Transform": transform,
                "illusion.MeshRenderer": {"mesh": f"{EXTERNAL}{item['model']}#mesh/{mesh}", "submesh": submesh,
                                          "material": f"{EXTERNAL}{material}" if material else "", "layers": 1,
                                          "castShadows": bool(item.get("shadows", True)), "visible": True,
                                          "lodBias": bias, "decalLayers": 1}}})
    return entities


def props_scene(items, external: Path):
    """A scene of a "Mapped Props" root at the origin and the Entities of every item whose model is there."""
    identity = {"position": [0.0, 0.0, 0.0], "rotation": [0.0, 0.0, 0.0, 1.0], "scale": [1.0, 1.0, 1.0]}
    entities = [{"id": entity_id(1), "components": {"illusion.Name": {"value": PROPS_ROOT},
                                                     "illusion.Transform": identity}}]
    models = {}
    for item in items:
        if not there(external, item["model"]):
            continue
        if item["model"] not in models:
            models[item["model"]] = Model(external / item["model"])
        entities += prop_entities(item, models[item["model"]], entity_id(1), len(entities) + 1)
    return {"format": "illusion.scene", "version": 2, "types": MESH_RENDERER_TYPES, "settings": {},
            "entities": entities}


def surface_material(entry, external: Path):
    """The .material of a `materials` entry with `textures` (slot to a file of the pack folder, such as a fetched
    texture) and `values` (factors): None unless every texture is there."""
    textures = entry.get("textures", {})
    if any(not there(external, path) for path in textures.values()):
        return None
    values = entry.get("values", {})
    no_texture = {"image": -1, "wrapU": "Repeat", "wrapV": "Repeat"}
    material = {"name": Path(entry["asset"]).stem, "baseColorFactor": [1.0, 1.0, 1.0, 1.0], "metallicFactor": 0.0,
                "roughnessFactor": 1.0, "emissiveFactor": [0.0, 0.0, 0.0], "normalScale": 1.0,
                "occlusionStrength": 1.0, "alphaCutoff": 0.5, "alphaMode": "Opaque", "doubleSided": False,
                "windSway": 0.0, "windFlutter": 0.0, "diffuseTransmission": 0.0,
                "diffuseTransmissionColor": [1.0, 1.0, 1.0]}
    material.update(values)
    for slot, _ in TEXTURE_SLOTS:
        material[f"{slot}Texture"] = no_texture
    return {"format": "illusion.material", "version": 1, "material": material,
            "textures": {slot: f"{EXTERNAL}{textures[slot]}" if slot in textures else "" for slot, _ in TEXTURE_SLOTS}}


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
        if check:
            continue
        for extract in props.get("modelMaterials", []):
            material = model_material(extract, external)
            if material is not None:
                write_json(external / extract["material"], material)
        items = list(props.get("items", []))
        for scatter in props.get("scatter", []):
            items += scatter_items(scatter)
        if items:
            scene = props_scene(items, external)
            if len(scene["entities"]) > 1:
                write_json(external / props["asset"], scene)
            elif (external / props["asset"]).is_file():
                (external / props["asset"]).unlink()
    for model in mapping.get("models", []):
        if check:
            continue
        if "materialFrom" in model:
            material = model_material(model, external)
            if material is not None:
                write_json(external / model["material"], material)
        for part in model.get("parts", []):
            if bake_part(model, part, external) and "materialFrom" in part:
                material = model_material(dict(part, asset=model["asset"]), external)
                if material is not None:
                    write_json(external / part["material"], material)
    for entry in mapping.get("materials", []):
        if "textures" in entry and not check:
            material = surface_material(entry, external)
            if material is not None:
                write_json(external / entry["asset"], material)
            elif (external / entry["asset"]).is_file():
                (external / entry["asset"]).unlink()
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
