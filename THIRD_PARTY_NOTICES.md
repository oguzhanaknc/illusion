# Third-party notices

illusion uses the following third-party software. Versions are pinned in `cmake/Dependencies.cmake`.
"Shipped" means the code is linked into games built with illusion; licence texts for shipped components
must be included with distributed games (the export pipeline will collect them automatically).

| Component | Version | Licence | Use | Shipped |
| --- | --- | --- | --- | --- |
| [doctest](https://github.com/doctest/doctest) | 2.5.3 | MIT | Unit tests | No |
| [nanobench](https://github.com/martinus/nanobench) | 4.6.0 | MIT | Benchmarks | No |
| [Tracy](https://github.com/wolfpld/tracy) | 0.14.1 | BSD-3-Clause | Profiling (only in `ILLUSION_PROFILING` builds) | Profiling builds only |
| [GLFW](https://github.com/glfw/glfw) | 3.5.1 | Zlib | Window, keyboard, mouse | Yes |
| [SDL](https://github.com/libsdl-org/SDL) | 3.4.18 | Zlib | Gamepads (joystick, haptic, HIDAPI, sensors only) | Yes |
| [glm](https://github.com/g-truc/glm) | 1.0.3 | MIT | Math | Yes |
| [Jolt Physics](https://github.com/jrouwe/JoltPhysics) | 5.7.0 | MIT | Physics | Yes |
| [Recast Navigation](https://github.com/recastnavigation/recastnavigation) | 1.6.0 (Recast, Detour, DetourCrowd, DebugUtils only) | Zlib | Navmesh baking, paths and crowds | Yes |
| [miniaudio](https://github.com/mackron/miniaudio) | 0.11.25 | Public domain or MIT-0 | Audio devices, mixing, WAV/FLAC/MP3 decoding | Yes |
| [stb_vorbis](https://github.com/nothings/stb) | v1.22 (from miniaudio 0.11.25 `extras/`) | Public domain or MIT | Ogg Vorbis decoding | Yes |
| [verblib](https://github.com/mackron/miniaudio/tree/master/extras/nodes/ma_reverb_node) | from miniaudio 0.11.25 `extras/nodes/ma_reverb_node` | MIT-0 or public domain (based on Freeverb, public domain) | Reverb | Yes |
| [NVRHI](https://github.com/NVIDIA-RTX/NVRHI) | commit `6b96fb0` | MIT | Graphics abstraction | Yes |
| [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) | 1.4.352 | Apache-2.0 OR MIT | Vulkan API headers | Yes (headers only) |
| [cgltf](https://github.com/jkuhlmann/cgltf) | 1.15 | MIT | glTF 2.0 import | Yes |
| [ufbx](https://github.com/ufbx/ufbx) | 0.23.1 | MIT or public domain | FBX import | Yes |
| [yyjson](https://github.com/ibireme/yyjson) | 0.13.0 | MIT | JSON (scene files) | Yes |
| [meshoptimizer](https://github.com/zeux/meshoptimizer) | 1.3 | MIT | Mesh levels of detail (simplification), vertex cache ordering | Yes |
| [stb_image, stb_truetype](https://github.com/nothings/stb) | commit `2c980bb` (stb_image v2.30, stb_truetype v1.26) | Public domain or MIT | PNG, JPEG and HDR decoding; TrueType and OpenType fonts baked into distance fields | Yes |
| [bc7enc_rdo](https://github.com/richgel999/bc7enc_rdo) | commit `b943862` (`bc7enc.cpp`, `rgbcx.cpp` only) | MIT or public domain | BC7, BC5 and BC4 texture encoding | Yes |
| [bcdec](https://github.com/iOrange/bcdec) | commit `80859ed` | MIT or Unlicense | BC texture decoding on the CPU | Yes |
| [Slang](https://github.com/shader-slang/slang) | 2026.19 | Apache-2.0 WITH LLVM-exception | Shader compiler, run at build time only | No |
| [Dear ImGui](https://github.com/ocornut/imgui) | 1.93.0 (docking) | MIT | Editor UI | No (editor only) |
| [ImPlot](https://github.com/epezent/implot) | commit `851cdbd` | MIT | Editor plots | No (editor only) |
| [Roboto](https://github.com/googlefonts/roboto) | v2.138 (commit `ab4876f`) | Apache-2.0 | Editor text font; the font of the showcase, tech demo and shooter samples and of the project templates (`UiText`) | Yes (the showcase, tech demo and shooter samples and projects created from a template, as a font Asset) |
| [Roboto Mono](https://github.com/googlefonts/RobotoMono) | commit `30867cc` | Apache-2.0 | Editor monospace font | No (editor only) |
| [Material Symbols](https://github.com/google/material-design-icons) | commit `49d4db3` (Rounded, variable) | Apache-2.0 | Editor icons | No (editor only) |

The plural rules in `engine/text/src/PluralRules.cpp` implement the cardinal plural rules of the Unicode
Common Locale Data Repository ([CLDR](https://cldr.unicode.org/), Unicode License V3).

The editor copies the licences of its fonts to `editor-data/licenses/` next to the editor executables.

Development tools that are not linked: CMake, Ninja, clang-format, Doxygen, MkDocs, Material for MkDocs,
mkdocs-static-i18n.

The Steamworks SDK is not distributed with illusion. Users supply it under Valve's Steamworks SDK
Access Agreement; it is the one proprietary, non-permissive dependency, optional and never committed or
downloaded (ADR 0056). A game built with `ILLUSION_STEAMWORKS_SDK` ships Valve's redistributable
`steam_api64.dll`, `libsteam_api.so` or `libsteam_api.dylib` under that agreement.

## Sample assets downloaded on demand

| Assets | Source | Licence | Use | Shipped |
| --- | --- | --- | --- | --- |
| bark_debris_01, boulder_01, celandine_01, dandelion_01, dead_tree_trunk, dead_tree_trunk_02, dry_branches_medium_01, fern_02, fir_sapling, fir_sapling_medium, fir_tree_01, forest_leaves_04, grass_medium_01, grass_medium_02, island_tree_01, Lantern_01, nettle_plant, periwinkle_plant, pine_roots, rock_face_01, rock_moss_set_01, rock_moss_set_02, root_cluster_01, shrub_01, shrub_02, shrub_03, shrub_04, stone_01, tree_small_02, tree_stump_01, tree_stump_02, weed_plant_02, wooden_axe, wooden_lantern_01 | [Poly Haven](https://polyhaven.com) | CC0 1.0 | The tech demo sample (`samples/techdemo/tools/fetch_assets.py`); not committed | No |
