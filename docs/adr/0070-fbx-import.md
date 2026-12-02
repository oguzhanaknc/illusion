# 0070. FBX import through ufbx into the glTF data path

- Status: Proposed
- Date: 2026-12-02

## Context

The engine imports models only from glTF (`loadGltf()`, ADR 0035). Much of the art a game team receives is
FBX: Mixamo and most animation libraries ship FBX only, store packs (Fab) offer FBX first, and the owner's
packs for the shooter (ADR 0069) include FBX weapons and Mixamo clips. Asking every user to convert files in
Blender is friction a commercial engine should not have, and an offline converter in the pipeline is one more
tool to pin, test and ship on three platforms.

What shapes the design: `ModelData` (meshes, materials, nodes, skins, clips) is the one CPU-side model the
cooker, the renderer, animation and physics read; sub-assets are named by path (`model.glb#skin/0`,
`#animation/<name>`); rig maps (ADR 0065) pair joints by name and topology; dependencies must be permissive,
pinned and verified.

## Decision

- **ufbx** (MIT, a single C file and header, no dependencies) parses FBX, binary and ASCII, 6.x and 7.x. It
  is private to `engine/assets/src`, added through `cmake/Dependencies.cmake` with an exact version and
  SHA-256, and its allocations go through the engine heap.
- `loadFbx()` returns the same `ModelData` as `loadGltf()`, and the cooker and the asset database treat
  `.fbx` like `.glb`: one asset kind, the same sub-asset paths (`model.fbx#mesh/N`, `#skin/N`,
  `#animation/<take>`), the same import settings sidecar. Nothing downstream knows the source format.
- Conversion at import, never at load: units to metres, axes to the engine's (+y up, right-handed, +z
  forward as glTF), geometric transforms and pivots baked into nodes, polygons triangulated, skin weights cut
  to four influences and normalised, takes resampled at their frame rate into the clip format, materials
  mapped from ufbx's PBR view (base colour, metallic-roughness, normal, emission, opacity) with textures
  resolved next to the file or extracted when embedded.
- Rig map generation (ADR 0065) normalises joint names for every format: a namespace prefix (`mixamorig:`)
  and an exporter's numeric suffix (`_01`) are dropped before matching, so Mixamo skeletons and their glTF
  conversions get a full humanoid map without a sidecar.
- Errors are recoverable (`Expected` with a reason and the file), never exceptions; ufbx's own limits
  (memory, file size) are set so that a corrupt file fails cleanly; a fuzz test feeds it truncated and
  mutated fixtures.

## Alternatives considered

- **Offline conversion (FBX2glTF, Blender).** Keeps the engine glTF-only, but adds a tool per platform to
  pin and ship, and users still convert by hand. Rejected.
- **Autodesk FBX SDK.** Proprietary licence, not redistributable with the engine's terms. Rejected.
- **Assimp.** Permissive, but large, slower, and its scene model would be a second path next to cgltf.
  Rejected.

## Consequences

- Importers grow by one small, well-tested C file; glTF stays the recommended format and the one the
  engine's own generated assets use.
- Every feature built on `ModelData` (skinning, retargeting, ragdoll profiles, hit volumes, LODs) works for
  FBX without change; fixtures are generated FBX files with the same content as the glTF fixtures.
- FBX features without a glTF counterpart (constraints, blend shapes beyond morph targets, cameras and
  lights in the file) are ignored with a log line until a package needs them.
