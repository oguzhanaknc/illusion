# Changelog

All notable changes to illusion are recorded in this file. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the engine follows
[Semantic Versioning](https://semver.org/spec/v2.0.0.html); the rules that decide which part of the
version changes are in the contributor guide ("Versions and releases"). The version comes from the
`project()` call of the root `CMakeLists.txt`; `ROADMAP.md` has the details of each milestone.

## [Unreleased]

### Added

- Values for every material shader (MAT-6, ADR 0079): the runtime Component `ShaderGlobals` holds eight `Vec4` that a game
  writes each frame and every `.shader` reads with `shaderGlobal(index)`; `kModuleApiVersion` 29: modules must be rebuilt.
- Cheaper shadows of point lights (SHADOW-6, ADR 0077): casters are drawn only into the cube faces that their box
  touches, Meshes of 512 triangles or more only with the clusters that a face and the view need, and at the level of
  detail that the light's texels ask for (`ShadowSettings::pointLodTexels`). `[MaxWorldOffset(metres)]` on the
  `Parameters` of a material shader (`ShaderAsset::maxWorldOffset`, shader format version 5) lets Meshes that it moves
  take part; `RenderStats::pointShadowTriangles`; benchmark `render/point-shadow-clusters-100`.
- Contact shadows of the sun and moon of a `SkyAtmosphere` (SHADOW-5): `SkyAtmosphere::contactShadows`, on by default,
  so scenes with one get them now. The module API version is 28. Contact shadows of the sun and moon end at
  `ContactShadowSettings::maxDistance`, and probe captures and bakes draw none.
- Foam and caustics for water (WATER-2, ADR 0078): `builtin:/shader/water` gathers foam at the shore, around what stands in
  the water and where a `foamMap` says, and the sun draws moving lines of light on the bed (`caustics`, on by default;
  `SurfaceOutput::caustics`, `causticsSize`, `causticsTime`). `illusion/WaterCaustics.slang` gives the pattern to the shaders of beds in
  scenes under water.
- Water (WATER-1, ADR 0078): the material shader `builtin:/shader/water` for lakes and streams on any mesh, seen through to
  the bed with refraction, coloured by its depth, with soft shores, reflections, wind ripples and currents, lit by every
  light of the scene. It is a shader of the new shading model `Water` (`ShadingModel::Water`; `SurfaceInput::waterDepth`,
  `SurfaceOutput::absorption`, `scattering`, `refraction` and `foam`), which games can use with the ripples of
  `illusion/Water.slang`; `RenderResources::waterShader()`, `RenderStats::waterSurfaces`; benchmark `render/water-1080p`.
- Sixteen textures per material shader instead of eight (MAT-5, ADR 0063 addendum): `kMaxShaderTextures` is 16 and
  `shaderTextureBindings()` tells how many the bound passes bind. Shaders with up to eight textures compile to the same
  code and bind as many as before.
- Grass scattered by the GPU (GRASS-1, ADR 0076): the `Grass` Component covers a ground mesh with instances of a tuft
  around the camera in every frame, thinned with distance without popping, culled by frustum and Hi-Z, with levels of
  detail, density from a vertex colour (`GrassDensity`), slope limit and any material, wind included; nothing is stored
  per tuft. `RenderGrass`, `SceneRendererDesc::maxGrassInstances`, `RenderStats::grassFields`,
  `SceneRenderer::readGrassInstances()`; `SurfaceInput::customData.x` is a random number per tuft; benchmark
  `render/grass-placement-64`.
- Levels of detail for architecture (SHADOW-3, ADR 0052): `MeshLodMode::Assembly` and the model import setting `lodMode`
  (`"general"`, `"assembly"`; sidecar version 4) for walls, roofs and other solid parts put together: no part is
  dropped, and pieces of a wall that was cut into meshes stay closed against each other in every level
  (`generateLods()` for a `ModelData`). Closed solids with hard edges are no longer thinned like foliage cards.
- Cached shadow cascades (SHADOW-2, ADR 0075): the sun's shadows of casters that do not change are kept in a map per
  cascade that scrolls with the camera (`ShadowSettings::caching`, on by default, and `cachedLightStep`), with
  `MeshRenderer::shadowMobility` (`ShadowMobility::Auto`, `Still`, `Moving`), `RenderStats::cachedShadowCasters` and
  `RenderStats::shadowCacheCasters`; benchmark `render/shadow-caches-10k`. The module API version is 27.
- Shadow caster culling (SHADOW-1, ADR 0075): casters whose shadow falls on nothing in the view are no longer drawn
  into the cascades and the cube maps of point lights (`ShadowSettings::casterCulling`, on by default; the image
  does not change), with `ShadowCasterVolume`, `directionalCasterVolume()` and `pointCasterVolume()`; benchmark
  `render/shadow-caster-volumes-10k`.
- Terrain streaming (TERRAIN-4, ADR 0074): `Terrain::streamingDistance`, `TerrainStreaming` (the runtime
  Component `TerrainTileStreaming`: tiles within the distance of a view are resident and are released after a
  cooldown, ranked by distance; `GameSession` runs it from the main camera); the render and physics resolvers
  load resident tiles nearest first (`kTerrainLoadsInFlight` at a time, one tile's textures per frame) and
  free the textures, materials and height fields of released tiles, which neither draw nor collide; the
  per-terrain overview (`TerrainOverview`, the `OVRV` chunk of the first tile's file, `makeTerrainOverview()`)
  drawn where tiles are not resident (`RenderTerrainOverview`, `RenderStats::terrainOverviewNodes`); benchmark
  `render/terrain-streaming`.
- Terrain holes (TERRAIN-3, ADR 0074): the `HOLE` chunk of `.terrain` files with one bit per quad
  (`TerrainTileData::holes`, `setTerrainHole()`, `terrainQuadIsHole()`, `terrainHasHoles()`,
  `terrainSampleIsHole()`, `makeTerrainHoleTexels()`); tiles with holes draw through the masked variants of their
  terrain shader, which discard the pixels over a hole in every pass, while tiles without holes keep the opaque
  pipelines (`RenderStats::terrainMaskedNodes`); height field colliders leave out the triangles at hole samples
  (`kHeightFieldHole`). `[Terrain]` shaders must now declare `[Texture("white", "linear")] Texture2DSlot holes;`.
- Painted terrain layers (TERRAIN-2, ADR 0074): `Terrain::surfaceLayers` (`illusion.TerrainLayer`: material,
  tiling, triplanar slope, surface type), the `SPLT` chunk of `.terrain` files with two RGBA8 weight maps
  (`TerrainTileData::layerWeights`, `normalizeTerrainLayerWeights()`, `terrainLayerWeight()`), layer packing into
  texture arrays on a background Job (`packTerrainLayers()`, `TerrainLayerPack.hpp`), and `builtin:/shader/terrain`
  blending the four heaviest layers by height with triplanar projection on steep ground (`heightBlend`).
  Material shaders gain texture arrays (`Texture2DArraySlot`, `[TextureArray]`, `sampleTextureArray()`; bound
  at `t8` to `t11`, bindless through a second table in space 2) and `RenderResources::createTextureArray()`;
  bindless rendering now needs twice `kBindlessTextureCapacity` sampled images. Shader assets are version 4.
  Benchmark `render/terrain-1080p`.
- Terrain (TERRAIN-1, ADR 0074): the `illusion::terrain` library with the saved Components `Terrain`
  (`illusion.Terrain`: tile size, resolution, material, level-of-detail distance and morph ratio, shadows, layers,
  decal layers) and `TerrainTile` (`illusion.TerrainTile`: the tile's `.terrain` file), CDLOD node selection
  (`selectTerrainNodes()`) and CPU height sampling (`terrainHeightAt()`, `terrainNormalAt()`); the `.terrain`
  tile format (`encodeTerrainData()`, `decodeTerrainData()`, `AssetKind::Terrain`, checked by `cookAssets()`);
  `[Terrain]` material shaders with a morphing vertex stage and `builtin:/shader/terrain`; terrain nodes drawn as
  instances of one patch into the camera and shadow passes (`RenderTerrainTile`, `RenderStats::terrainNodes`);
  `ColliderShape::HeightField` and `PhysicsWorld::createHeightField()`. Shader assets are version 3.
- The shooter's facility is lit by three baked reflection probes and an irradiance volume (`assets/probes`, baked
  by `samples/shooter/bake.jsonl`); the shooter's scenes were built again with the contact shadow fields.
- Probes in the editor and in game code (PROBE-5, ADR 0073): the Editor commands `probe.list`, `probe.bake`
  (async: captures the edit scene in the viewport, writes the `.probes` files and sets each `data`), `probe.clear`
  and `probe.refresh`; the **Lighting** window with the state of every probe, box and probe gizmos
  (`ViewportVisualisers::probes`), the debug views `ReflectionProbes` and `IrradianceProbes`
  (`RenderDebugView`, `ViewportShading`), `.probes` files in the asset catalogue (kind "Probes"), the scripting
  API `ProbeService` (`refreshReflectionProbes()`, `refreshReflectionProbe()`; adapter `ProbeRefreshService`
  over `ProbeRefreshQueue`, which the player and the editor viewports drain into their renderers) and
  `kModuleApiVersion` 26: modules must be rebuilt.
- Contact shadows (PROBE-4, ADR 0073): the saved field `contactShadows` on `DirectionalLight` (on by default, for
  the shadowed light), `PointLight` and `SpotLight` (off by default; they get small shadows without a shadow map),
  `ContactShadowSettings` in `PostProcessSettings` (`enabled`, `length`, `steps`, `thickness`, `maxDistance`) and
  `RenderSettings::contactShadows`; a short ray per light marches through the depth copy of the screen-space
  reflections, which is made also when they are off.
- Irradiance volumes and specular occlusion (PROBE-3, ADR 0073): the saved Component `IrradianceVolume`
  (`illusion.IrradianceVolume`: a box of probes with L2 SH irradiance and octahedral distance maps, blended by
  priority and blend distance and with the sky, with back-face and Chebyshev visibility weights and normal and
  view biases), its runtime `RenderIrradianceVolume`, `IrradianceVolumeSettings` in `SceneRendererDesc`,
  `RenderStats::irradianceVolumes`, `irradianceVolumeUploads` and `irradianceVolumesDropped`, the bake
  `bakeIrradianceVolumes()` (`ProbeBake.hpp`; probes inside geometry are marked dead through
  `SceneRendererDesc::backFaceMask`), reflection probes normalised by the irradiance around the shaded point,
  and cone specular occlusion from GTAO's bent normals. The `.probes` format is version 2 (`ProbeKind::Irradiance`,
  `ProbeData::probeCounts`): version 1 files must be baked again.
- Baked reflection probes (PROBE-2, ADR 0073): the `.probes` file (`ProbeData.hpp`: `encodeProbeData()`,
  `decodeProbeData()` with `ProbeDataError`), `AssetKind::Probes`, BC6H cooking of probe files in the asset cooker
  and `illusion_pack` (`compressProbeData()`, `decompressProbeData()`), the saved field `ReflectionProbe::data`
  (a probe with data is uploaded into its slot and not captured unless `Realtime` or refreshed; resolved into
  the runtime `RenderReflectionProbe`), `SceneRenderer::readReflectionProbe()`,
  `ReflectionProbeSettings::capturesSeeProbes`, `RenderStats::reflectionProbeUploads` and the two-bounce bake
  `bakeReflectionProbes()` (`ProbeBake.hpp`).
- `Animator::applyRootMotion` (saved, default true): off, a graph's root motion is removed from the pose but
  not applied, for characters that game code moves with clips that are not "in place".
- glTF `KHR_texture_transform`: the import bakes the transform into the UVs; a material whose textures
  disagree takes the base colour texture's transform, with a warning.
- Cursor capture in the scripting API (SHOOTER-10): `InputService::setCursorCaptured()` and `isCursorCaptured()`
  (module API version 25; modules must be rebuilt). The player hides and locks the cursor while the game asks,
  frees it on focus loss and takes it back on a click; the shooter and the tech demo ask in gameplay only.
- A `TwoBoneIk` target under a `BoneAttachment` of the same Animator follows the socket's joint without lag
  (SHOOTER-10): the shooter's player and soldiers hold their weapons with both hands.
- The shooter's documentation (SHOOTER-8, ADR 0069): the walkthrough "How the shooter is built" (English and
  Turkish, `tutorials/shooter.md`) from the scenes that `build.jsonl` replays to the export, with code taken from
  the repository, and the project's README as the quick start (build, fetch the CC0 packs, run, place your own
  packs). Every file of `assets/manifest.json` has a stable Poly Haven URL, a size and a SHA-256, which
  `tools/fetch_assets.py` verifies.
- The shooter's facility at night and the outpost's near ground (SHOOTER-7d, ADR 0069): a decal shader of ground
  and wall marks (`assets/shaders/ground.shader`: puddles, oil, worn lines, dirt, leaves, grime from noise), wet
  ground and painted lines, buildings with doors, stairs, louvres and downpipes, warm and cold lights within the
  renderer's 16 point lights, moonlight fill and rim light, a thinner ground mist; grass clumps, ground patches,
  log fences and the owner's trees in leaf (props `lodBias`) at the outpost.
- The shooter's level art (SHOOTER-7c, ADR 0069): the outpost and the facility are drawn by a generated kit of
  bevelled pieces (`assets/models/kit.gltf`, `tools/make_kit.py`): a terrain rising into hills, a palisade, log
  cabins, a watchtower, a radio mast, sandbags, barrels, fences, lamps, a fire pit and pine forests at the
  outpost; concrete walls, clad industrial buildings, warehouses, a pipe bridge, a catwalk, containers, trucks,
  chimneys and sign decals at the facility, with lamps that light, a graded `PostEffects` per level and a
  moonlit sky. The colliders are unchanged, so the navmeshes and scripted runs are too. The mapping gains model
  `parts` (further skinned meshes baked on a joint: the operator's head gear and eyelashes), props `hide`,
  deterministic `scatter` on the terrain, `modelMaterials` and textured `materials`; `assets/manifest.json` pins
  134 Poly Haven CC0 files for the levels' materials and props.
- Hitch-free loading (SHOOTER-7b, ADR 0071): background jobs (`JobSystem::submitBackground()`,
  `JobSystem::BackgroundScope`, `JobSystemDesc::backgroundWorkers`) in a queue of their own that workers take
  only when no frame job waits and a frame's `wait()` never runs; the `AssetStreamer`, environment bakes and
  navmesh tile rebuilds use them. `UploadQueue` uploads a model one image or mesh at a time, new textures share
  the texture upload budget of mip streaming, and `SceneRendererDesc::backgroundPipelines` (on in the player)
  builds material pipelines on background jobs instead of in the frame that first draws them.
  `FrameTimeStats` (median, percentiles, worst frame, frames over a multiple of the median) and the player's
  `--frame-stats` and `--scene <virtual path>` options; a frame-time budget test of the exported shooter's
  outpost and the benchmark `jobs/frame-while-loading`. The player's `--frame-log <file.csv>` writes the CPU
  and GPU pass times of every frame; the editor's Game view builds pipelines in the background during Play
  (`SceneRenderer::setBackgroundPipelines()`), its viewports pace their frames with the new `FramePacer` (no
  more "maxVersions = 16" errors) and the headless editor renders the shown viewports every frame with
  `--render-viewports`; `AnimationWorld` copies the clips of a loaded file on
  a background job; shadow casters narrower than a texel are skipped; `illusion_pack --cook` compresses
  images on every hardware thread (`AssetDatabase::setJobSystem()`).
- The shooter's presentation (SHOOTER-7, ADR 0069): muzzle flashes with a flash of light, tracers, impact sparks
  and dust, bullet holes on the level (`DecalService`), the mech's explosion and scorch mark, the sounds of the
  weapons, reloads, impacts, the mech and the creature, footsteps on dirt and concrete, an ambience per level and
  music that turns to its combat section while shots are fired; a dusty `VolumetricFog` with light shafts and
  `Wind` at the outpost and a night mist at the facility. The effects are the emitters of
  `assets/prefabs/effects.scene`, moved and burst by `Effects.cpp`; sounds, music, sprites and decals are
  generated by `tools/make_effects.py`. GPU goldens of the outpost, the facility and a burst on the range, and a
  smoke test of the exported `shooter_game`. With the owner's packs the SWAT operator gets a brighter copy of its
  near-black material (`materialFrom` in `mapping.json`) and holds the rifle in both hands (the mapped graphs'
  `aim` layer becomes `Override`, `blends`).
- The shooter's UI flow (SHOOTER-6, ADR 0069): the game starts in a main menu (`assets/scenes/menu.scene`: New
  game, Continue, Load game, Settings, Quit) and every level shows a HUD (health, weapon and ammunition,
  crosshair that opens with the spread, damage direction, compass, objective and marker), a pause menu (Escape),
  settings (window mode, resolution, VSync, render scale, quality, depth of field, motion blur, volumes,
  language), a controls screen with the glyph of each action, three save slots (a slot of another mission loads
  that mission's scene first), a loading screen and a mission-complete panel. The canvases are
  `assets/scenes/ui.scene`, instantiated by the module and `Persistent`; the texts are in the English and
  Turkish string tables. The controls screen rebinds an action (the next key or button, Escape cancels; saved for the
  next start) and resets to the defaults, and each save slot shows its image (SHOOTER-6a API).
- Rebinding, saved bindings and image refresh for game modules (SHOOTER-6a, ADR 0012 and ADR 0057 addenda):
  `InputService::beginCapture()`, `pollCapture()` and `cancelCapture()` capture the player's next input as a
  binding (device filter, cancel inputs on any device; actions and the UI pointer get no input until it is
  released), `bindingLabel()` and `bindingGlyph()` give a binding's label and glyph id, `saveBindings()` writes
  the bindings to `user:/input/bindings.txt` (`cache:/input/bindings.txt` in Play mode,
  `GameSessionDesc::bindingsFile`), which `GameSession::start()` reads all or nothing over the defaults, and
  `resetBindings()` restores them. `UiService::setImage()` shows an image on a UI element and `reloadImage()`
  reads an overwritten file (a slot image) again. `UiRenderAssets` replaces the least recently used image
  instead of refusing new ones past `maxImages`. Module API version 24.
- Real assets for the shooter (SHOOTER-5d, ADR 0069): `samples/shooter/assets/mapping.json` names which file of
  the git-ignored pack folder `assets/external` replaces which placeholder (models with their joint names,
  rotation, scale, aim axis and hit-volume profile; materials; animation graphs with their clips per state;
  sockets, the weapon a model holds; props that dress a scene), and the game module puts every mapped asset that
  is there in place of its placeholder after each start, scene change and load, keeping the placeholders of the
  rest. `tools/map_assets.py` copies the owner's packs from the override folder (`<override>/shooter/`) and
  writes the mapped graphs and props scenes; the committed mapping is for the SWAT operator, the AK-47 and MAC-10,
  the Quaternius Universal Animation Library, Mixamo clips and forest props. `GameSession` now makes an Entity's
  `HitVolumes` anew when its skeleton or hit-volume profile changes. `loadGltf()` rebuilds the rest pose of a
  skin whose joint nodes carry no transforms from its inverse bind matrices (Sketchfab exports), so such
  characters stand upright at their authored size.
- FBX import (SHOOTER-5c, ADR 0070): `loadFbx()` reads binary and ASCII FBX 6.x and 7.x files through ufbx 0.23.1
  (MIT, private to `illusion::assets`) into the same `ModelData` as glTF, in metres with +y up, pivots and geometric
  transforms baked, polygons triangulated, the four strongest skin weights renormalised, materials from the file's
  PBR view (separate roughness and metalness Textures packed into one), embedded Textures or ones next to the file,
  and every take with keyframes resampled into a clip; bones without a skin (Mixamo's "Without Skin" downloads)
  become a skeleton of their own, so their takes retarget. `isModelFile()` and `loadModelFile()` pick the importer;
  the cooker, the import settings sidecar, the asset database and streamer (cache key `fbx:1`), the asset browser,
  `asset.thumbnail`, `animation.rig` and the export take `.fbx` like `.glb`; Mixamo rigs (`mixamorig:Hips_01`) map
  as humanoid.
- Skeletal hit volumes and look-at target joints (SHOOTER-3b, ADR 0061 addendum): the saved `HitVolumes` puts
  query-only capsules on the joints of an Animator (the parts of a `.ragdoll` profile, widened by `padding`, plus
  extra `volumes` such as weak points), named by body part and surface type in `parts`; they follow the drawn pose
  every update, collide with nothing, are seen by queries on their `layer`, and hand over to the ragdoll's parts
  while it runs. `RaycastHit` and `ShapeCastHit` report the `bodyPart` that was hit (`BodyPart`); the `ignore`
  Entity of a query skips all its bodies. `LookAt` gains `targetJoint` (a joint of the target's Animator, so a
  head looks at another character's head) and `targetOffset`, `TwoBoneIk` gains `targetOffset`. Module API
  version 23. The shooter's head shots and weak points use the hit volumes, and its Guide looks at the player's
  head.
- Data files for game modules (PLAY-8, ADR 0068): `SceneService::fileSize()` and `readFile()` read a whole file
  of the read-only game mounts `assets:` and `settings:` into the module's own buffer, the same in Play mode and in
  the player (packed archives); `user:`, `cache:` and editor mounts are refused, a buffer smaller than the file
  reads nothing, and `lastError()` says why a call failed. The showcase module reads `assets:/data/tuning.json`.
- Gameplay foundations in the editor, the asset fetcher and the manual (PLAY-7, ADR 0068, accepted): the commands
  `game.clock` (pause and time scale of the running game's own clock, apart from `play.pause`), `game.load_scene`
  (changes the running scene and answers when it is ready, or why it failed) and `game.settings` (the runtime
  settings of `SettingsService`, validated per field) for Play sessions; Inspector sections for `DayNightCycle` (a
  time-of-day slider), `CharacterMovement`, `MusicTrack` and `UiAnchor`, and Scene view overlays for the head of a
  `CharacterMovement` and the sway box of a `LightAnimator`. `tools/fetch_assets.py` fetches the pinned files of a
  pack from a JSON manifest (size and SHA-256 checked) through a cache outside the repository, with a local
  override folder for your own packs; the tech demo's fetcher is its manifest. The tutorial "A settings menu and a
  loading screen" and the manual pages of PLAY (EN/TR) are complete.
- World-space UI anchors, music and mixer snapshots (PLAY-6, ADR 0068): the saved `UiAnchor` places an element
  over an Entity or a world point (objective markers, name plates, health bars, damage numbers), projected with
  the camera of `UiWorld::setCamera()` (`GameSession` gives it the main camera), hidden or held at the screen edge
  (`clampToEdge`, `edgeMargin`) off screen and behind the camera, and faded by distance (`fadeStart`, `fadeEnd`);
  the runtime `UiAnchorState` reports where it went. The saved `MusicTrack` has named `MusicSection`s that play from
  their start and loop from `loopStart`; `AudioWorld::playMusic()` cross-fades sample by sample on the audio
  thread, `stopMusic()` fades out, `music()` reports the track and section. The saved `MixerSnapshot` blends the
  master and bus volumes and low- and high-pass filters by its weight over `blendSeconds` of real time
  (`blendSnapshot()`, `snapshotWeight()`; `AudioWorld::update(gameSeconds, realSeconds)`). `AudioService` gains
  `playMusic()`, `stopMusic()`, `music()`, `blendSnapshot()` and `snapshotWeight()`: module API version 21.
- Animated lights and the time of day (PLAY-5, ADR 0068): the saved `LightAnimator`
  (`illusion/render/LightAnimation.hpp`) flickers, pulses or wavers the intensity and position of the `PointLight` of
  its Entity (`Steady`, `Flicker`, `Pulse`, `Noise`; `level`, `depth`, `frequency`, `phase`, `seed`, `wobble`), and with
  `followDayNight` mixes it towards `nightIntensity` as the sun sets. The saved `DayNightCycle` runs the clock of
  the `SkyAtmosphere` of its Entity (`dayLength`, `speed`) and keeps a `DayNightState` (`night` with hysteresis,
  `sunHeight`, `dusk`, `changes`, `days`) that modules read. `GameSession` runs both in its new Lights step. The
  tech demo's campfire, neon, lanterns and clock use them.
- Characters (PLAY-4, ADR 0068): the saved `CharacterMovement` (`illusion/physics/CharacterMovement.hpp`) walks,
  runs, crouches, jumps and turns a `CharacterController` from the input actions it names (or from the
  `CharacterMovementInput` game code writes), with acceleration, air control and a first-person head bob on a
  child Entity; slopes and steps stay the controller's. Surface types (`SurfaceType`, `illusion/core/SurfaceType.hpp`):
  `Collider::surface`, or the `"surface"` of the `.material` file of the Entity's `MeshRenderer`, reported by
  `RaycastHit`, `ShapeCastHit`, `ContactEvent`, `CharacterBody::groundSurface` and `PhysicsWorld::surfaceOf()`;
  the project lists them in `PhysicsSettings::surfaceTypes`. The saved `Footsteps`
  (`illusion/runtime/Footsteps.hpp`) steps by stride or by animation events, plays a sound per surface type and
  reports an AI noise with walk and run radii. `GameSession` runs both in its new Characters step. The tech demo's
  walker and footstep noises use them.
- Runtime settings (PLAY-3, ADR 0068): `SettingsService` (`USES runtime`) reads and changes the window mode and
  resolution (with the display's resolutions), vsync, the frame limit, the render scale, the quality level, depth
  of field and motion blur and the volumes while the game runs; an invalid value returns a `SettingsError`. The
  player applies a change at the start of the next frame (`Window::setMode()`, `Platform::displayResolutions()`)
  and saves the settings to `user:/settings.json`, which overrides the project's `settings:` values at the next
  start; a missing, corrupt or invalid file leaves the project's values with a warning in `player.log`. Play mode
  applies the render scale, quality, post effects and volumes and records the window settings.
  `WindowMode` moved to `illusion/core/WindowMode.hpp` (still included by `illusion/platform/Window.hpp`).
- Readiness and scene changes (PLAY-2, ADR 0068): after a scene loads, `GameSession` holds physics, AI and
  navigation until its colliders, navmeshes, behaviour trees and animation graphs are loaded (the project setting
  `holdUntilReady` in `settings:/loading.json`, on by default), so bodies no longer fall through a floor that is
  still cooking; `SceneService::isReady()` and `loadingProgress()` drive a loading screen.
  `SceneService::loadScene()` replaces the running scene, keeping the Entities with the new saved `Persistent` tag,
  with `LoadSceneOptions`, `currentScene()` and the `Progress`, `Swapped`, `Ready` and `Failed` events of
  `pollEvents()`; `GameSessionDesc::scene` names the host's scene. Slot files name their scene
  (`SaveFileMetadata::scene`), and loading a slot of another scene loads it first. The tech demo's orbs and
  lanterns are dynamic in the scene; its ground raycast and prop flipping are gone.
- The game clock and finding Entities (PLAY-1, ADR 0068): `SceneService::setPaused()` and `setTimeScale()` (0 to 4)
  stop or scale physics, animation, AI, navigation, particles, cameras, decals and the pausable audio buses
  (`AudioSettings::pausableBuses`, Music and UI keep playing) while UI, input and modules run on real time;
  modules read both steps with `ModuleContext::realDeltaSeconds()` and `gameDeltaSeconds()`, and the host with
  `GameSession::setPaused()`, `setTimeScale()` and `realTime()`. `SceneService::find()`, `findAll()` and
  `findTagged()` look Entities up by `Name` and by the new saved `Tags` Component. The tech demo's pause menu
  pauses the session.
- Cinematic post effects (POST-1 to POST-5, ADR 0067): depth of field from a physical thin lens (`DepthOfField`,
  `Camera::focusDistance`, `fStop` and `sensorHeight`; gather bokeh with near and far fields, a focus mode that
  meters a screen point), per-object and camera motion blur from the motion vectors (`MotionBlur`,
  `Camera::shutterAngle`), lens dirt and screen-space flares (`PostEffects` version 2), the quality levels
  `RenderQuality` in `settings:/render.json` with the switches `depthOfField` and `motionBlur`, and the lens of
  virtual cameras (`VirtualCamera` version 2: focus distance, f-number, shutter angle, a focus target kept in
  focus). Modules focus with `CameraService::setFocusDistance()`, `setFocusTarget()` and `setAperture()`. In the
  editor: the Rendering panel's **Depth of field**, **Motion blur** and **Effects quality**, the **Circle of
  confusion** shading mode, the focus plane and sharp range of a selected camera in the Scene view, the command
  `camera.focus` (undoable) and the lens in `camera.status`. The Rendering, Cameras and scripting API manuals
  describe them.
- Decal shaders (DECAL-1): `[Decal("...")]` marks a material shader that writes the decal channels
  `BaseColor`, `Normal`, `ORM` and `Emission`; `ShaderCompiler` compiles it into the passes `decal` and
  `decalEmission`, `Decal.slang` provides the decal helpers and `builtin:/shader/decal` is the standard decal.
  The cooked shader format is now version 2, so shader caches are cooked again.
- Decal renderer (DECAL-2): the saved `Decal` Component projects a decal material onto opaque and
  alpha-masked surfaces inside a box, through a decal buffer that every forward shader reads before lighting
  and an emission pass for glowing decals. `MeshRenderer::decalLayers` and the `.material` key `receiveDecals`
  choose the receivers (skinned models start with none), `SceneRendererDesc::decals` turns the passes off, and
  `RenderStats::decals`, `decalDrawCalls`, `decalsDropped` and `RenderGpuTimings::decals` report them. The SDK
  installs the built-in `.shader` files in `share/illusion/shaders`. See the new Decals page of the manual.
- Pooled decals (DECAL-3): `DecalService` (`USES render`) spawns decals from game modules into the session's
  fixed-capacity `DecalPool`, which replaces the oldest when full, fades them in and out, moves decals attached
  to an Entity and retires them with it; the project setting `settings:/decals.json` (`DecalSettings`) sizes
  the pool, `GameSession::decals()` gives it to the host and `RenderView::decals` draws it.
- Decals in the editor (DECAL-4): the Scene view draws the box and projection arrow of every `Decal` (the **Decals** visualiser), and the commands `decal.list`, `decal.place` (undoable) and `decal.pool` (play sessions) list decals, place one on a surface point and show or clear the pool of spawned decals. The Decals manual is complete, with a tested decal shader, and the Material shaders manual has a Decal shaders section. The module API version is 15 since `DecalService` (DECAL-3), so modules built before it must be rebuilt.
- Foundation (M0): CMake presets, pinned dependencies, CI on Windows, Linux and macOS, the core library,
  memory allocators, the Job System, the archetype ECS, Tracy profiling, benchmarks with budgets and the
  English/Turkish documentation site.
- Platform (M1): windows and keyboard/mouse input (GLFW), timers, the virtual file system, the event bus,
  the Vulkan 1.3 render device through NVRHI and the Slang shader pipeline.
- Input (M2): Xbox and DualSense gamepads through SDL3 (rumble, LED, gyro, touchpad, adaptive triggers),
  action mapping, rebinding and per-device glyphs.
- Renderer (M3): glTF import, PBR, image-based lighting, cascaded soft shadows, GTAO, the HDR pipeline with
  bloom, tonemapping and TAA, GPU occlusion culling and bindless materials.
- Assets (M4): binary serialization, stable asset ids, the import cache, asynchronous streaming and packed
  archives (`.illpak`, `illusion_pack`).
- Gameplay services (M5): component reflection and JSON scenes, Jolt Physics (bodies, colliders, character
  controller, joints, queries) and audio through miniaudio (3D sound, buses, filters, reverb).
- Game modules (M6): hot-reloadable C++ game modules with semver, service injection and Component
  migration across reloads.
- Editor and AI control (M7): the editor with its panels, undo, Play mode and gizmos, the command catalogue
  over JSON-RPC and MCP, `illusion_ctl`, `illusion_mcp`, and the acceptance test in which an agent builds a
  Tetris-like game.
- Particle effects (PFX): saved emitters, a deterministic CPU simulation, GPU billboards and a GPU
  simulation path.
- Tech demo (DEMO): mouse look, wind, a day and night sky and the forest clearing sample.
- AAA look (GFX): automatic exposure and colour grading, volumetric fog, point light shadows, levels of
  detail with cross-fades and leaf translucency.
- Texture compression (TEX): BC4, BC5, BC6H and BC7 encoding on import, compressed GPU upload,
  compressed environments and mip streaming.
- Release pipeline (M8): the player (`illusion::player`), the player SDK, `export.build` with packages and
  signing hooks, the Export window, `StoreService` with an optional Steamworks backend, and the engine
  package (editor, tools and SDK in one archive per platform) with its release workflow.
- Game UI (UI): fonts as an Asset kind with baked SDF glyphs, the saved UI Components (canvas, element,
  image, text, stack, grid), anchored layout and canvas scaling, `UiRenderer`, string table keys for text,
  interaction with the pointer, the keyboard and gamepads (buttons, toggles, sliders, focus, modal canvases),
  `UiService` for game modules (find, text, visibility, values, focus, events, language) and
  `SceneService::requestExit()`, with which a module ends the game in the player and in Play mode; text
  fields, scroll views and input glyphs (`UiTextField`, `UiScrollView`, `UiGlyph`); the Editor commands
  `gameui.create`, `gameui.layout`, `gameui.click` and `gameui.focus` with the Entity > Game UI menu, and the
  Game view showing the scene's UI also outside Play mode; transitions (`UiTransition`), text outlines and
  shadows, canvas editing in the Game view (`gameui.pick`, `gameui.place`, `gameui.set_anchors`), a HUD and a
  pause menu in the tech demo and the Tetris acceptance game, the manual page, the architecture page and the
  tutorial "A HUD and a pause menu".
- Saved games (SAVE): the `Saved` tag, checksummed slot files with a backup and a slot image, the capture and
  application of the tagged Entities, `SaveService` for game modules (`USES save`) with its save thread, the
  cloud mirror through `StoreService`, `settings:/save.json`, the Editor commands `saves.list`, `saves.write`,
  `saves.load` and `saves.remove`, Save and Load in the tech demo's pause menu, the manual page "Saved games"
  and the HUD tutorial's section "Save and load".
- Skeletal animation (ANIM-1): skins and clips imported from glTF, the saved `Animator` Component and the
  runtime `AnimationPose`, pose evaluation on the Job System and GPU skinning with motion vectors, shadows
  and picking, scrubbing in the editor and the manual page "Animation".
- Animation graphs (ANIM-2): `.animgraph` files (layered state machines with 1D and 2D blend spaces,
  cross-fading transitions on parameters and triggers, masked and additive layers, state events and root
  motion), `Animator::graph`, root motion applied to the `CharacterController` or the Transform,
  `AnimationService` for game modules (`USES animation`: parameters, triggers, states, events and `play()`),
  the manual section "Animation graphs" with a complete example and the tutorial "Animate a character".
- Sockets (ANIM-3a): the saved `BoneAttachment` Component makes a child Entity follow a joint of its parent's
  Animator with an offset (kinematic bodies on it follow too), and `AnimationService::jointTransform()` gives
  game modules a joint's world-space placement; the manual section "Sockets".
- Look-at and IK (ANIM-3b): the saved `LookAt` (a head and up to three ancestors turned towards an Entity or a
  point, clamped and smoothed), `TwoBoneIk` (analytic two-bone IK with a pole, on the Animator's Entity or its
  children) and `FootPlacement` (feet kept on the ground by raycasts in the game session, the pelvis lowered
  for the lower foot) Components, `AnimationService::setLookAtTarget()`, `setIkTarget()` and `setIkWeight()`,
  and the manual sections "Look-at", "Two-bone IK" and "Foot placement".
- Spring bones and ragdolls (ANIM-3c): the saved `SpringBone` Component (a joint chain of up to 32 joints
  swings with Verlet integration in fixed steps of 1/60 s, with sphere colliders) and `Ragdoll` Component
  (Jolt capsule bodies and swing-twist limits from a `.ragdoll` profile or generated from the skeleton, blended
  in and out of the animation), `AnimationService::setRagdoll()`, and the manual sections "Spring bones" and
  "Ragdolls".
- The tutorial "Animate a character" (ANIM-3d) gained a lantern on a socket, a head that follows a target, foot
  placement on a step and a ragdoll, and the manual lists the benchmarks of spring bones and ragdolls.
- Animation in the editor (ANIM-4): the Editor commands `animation.list`, `animation.status`,
  `animation.set_parameter`, `animation.trigger`, `animation.scrub` and `animation.validate`; the Animator's
  Inspector card with the clip or graph, a timeline scrubber (one undo step per drag), the state of each layer,
  the parameters and the last events in Play mode; the Skeletons visualiser of the Scene view (bones, joints, IK
  targets, spring chains and ragdoll parts in theme colours, `viewport.set_overlays` `skeleton`);
  `AnimationWorld::clip()` and `AnimationWorld::graphBinding()`; `animation.status` in the edit World reports
  the poses of the Scene view, and the manual shows the tech demo's creature in the Inspector.
- Navigation meshes (NAV-1a): the Recast Navigation 1.6.0 dependency, the library `illusion::nav`, the saved
  `NavMeshSurface`, `NavArea`, `NavLink`, `NavObstacle` and `NavAgent` Components, a tiled navmesh bake from
  colliders on the Job System with identical bytes for any worker count, per-tile input hashes with
  `rebakeStaleTiles()`, the checksummed `.navmesh` file and the manual page "Navigation".
- Run-time navigation (NAV-1b): `NavWorld` loads the `.navmesh` files of the NavMeshSurfaces or bakes them,
  rebuilds the tiles of changed sources in the background, and answers `findPath()`, `nearestPoint()`,
  `raycast()` and `randomPoint()` queries with `NavQueryFilter` and area costs; `drawDebug()`, the Nav yard
  of the showcase and the manual sections "Run time" and "Queries".
- Navigation in the editor (NAV-1e): the Editor commands `nav.bake` (changed tiles only, writes the `.navmesh`
  and sets `NavMeshSurface::data`), `nav.status`, `nav.path` and `nav.debug`, the edit World's `NavWorld`, the
  navigation shown in the Scene views, a `nav.bake` step in the showcase build and the manual section "In the
  editor".
- Behaviour trees (NAV-2a): the library `illusion::ai` with `.behavior` files (blackboard keys, composites,
  decorators, guards with abort modes and leaves for movement and game actions), `parseBehaviorTree()`, the
  tick `tickBehaviorTree()` over a `BehaviorContext`, the geometry of sight and hearing, the Benchmark
  `ai/tick-1000` and the manual page "AI".
- AI in the game and for modules (NAV-2b, NAV-2c): `AiWorld` with perception (sight with line-of-sight
  raycasts, hearing, memory), the AI step of the game session, and `AiService` (blackboard writes and reads,
  game actions, noises, what an agent perceives) with the adapter `AiWorldService`.
- AI in the editor (NAV-2d): the Editor commands `ai.status` (running node, blackboard and perceived things of
  the agents of a play session), `ai.setValue`, `ai.noise` and `ai.validate` (a `.behavior` file's first error
  with its JSON path), the **Perception** visualiser over `AiWorld::drawDebug()`, the `BehaviorTree` kind of
  the Asset Browser, the manual page "AI" with a complete example tree and the tutorial "A creature that
  wanders and chases".
- The tech demo's creature (NAV-3): a rigged animal with idle, walk and run clips blended by its `NavAgent`'s
  speed, a navmesh over the clearing with a costly area around the campfire, and a behaviour tree that wanders
  around its den, chases the player it sees or hears (footsteps reported as noises), and goes home when it loses
  them; the HUD shows an alert while it chases, and the pause menu stops it.
- Material shaders (MAT-1): `.shader` files (Slang `surface()` and `worldOffset()` with `Parameters`
  attributes), the `ShaderCompiler` that runs the pinned `slangc` into 15 variants per shader with
  `file:line:column` diagnostics, the cooked `ShaderAsset` in the import cache, `illusion_pack --slangc
  --shaders`, `slangc` and the shader library in the SDK (`slang/`, `share/illusion/shaders`, `"slangc"` and
  `"shaders"` in `illusion-sdk.json`), and the quoted tool output of a failed export cook.
- Cameras for modules (CAM-3): `CameraService` (activate and deactivate, priority, follow and look-at targets,
  orbit and arm angles, shoulder swap, field of view, shakes and impulses, the live camera and the blend
  progress) with the adapter `CameraWorldService`, and the tech demo walker seen through a first-person virtual camera.
- Cameras in the editor (CAM-4): the Editor commands `camera.list`, `camera.status`, `camera.activate` (raises a
  virtual camera above the others, undoable) and `camera.preview` (the Game views look through a virtual camera of
  the edited scene), the frusta of virtual cameras in the Scene view (the live camera in yellow and the one a blend
  comes from in orange in a play session), and the manual sections "Rigs", "In the editor" and "Performance" of the
  page "Cameras".
- Material shaders in the editor (MAT-4): `.material` files of version 2 with `shader` and `parameters` by name
  (version 1 files read as they are), `ShaderLoader` (builds shaders on a background thread) and
  `RenderAssetCacheDesc::shaders`, the editor recompiling changed `.shader` files without blocking a frame and
  swapping them in with `updateShader()`, typed parameter widgets for materials in the Asset Browser, the asset
  kind `Shader`, the commands `material.compile` and `material.validate` (diagnostics with file, line and
  column), the showcase's `pulse.shader`, the manual page "Material shaders" and the tutorial "A dissolving
  surface" (EN/TR).
- Retargeted playback (ANIM-5b): a clip authored on one skin plays on another through the rig maps, retargeted
  once per clip and target skeleton at bind time (`bindRetargetedClip()`, `sampleClip()` with a
  `ClipRetarget`, `matchJoints()`, `rigHeightRatio()`, the `Skeleton`, `Scaled` and `Animation` translation
  modes), the `bindGraph()` overload with a `ClipSource`, `GraphBinding::clipRetargets` and `basePose`, joint
  names that resolve to rig bones (`findRigJoint()`) in graph masks, `rootMotion`, sockets, `.ragdoll` parts
  and `jointTransform()`, the benchmarks `animation/blend-300x60`, `animation/retarget-300x60` and
  `animation/retarget-bind-60`, the Small Strider and its hat in the showcase, and the manual section
  "Retargeting".

- Aim layers (ANIM-5c): the saved `Aim` Component (a spine chain turned until a joint points at a target, with
  its yaw and pitch written to graph parameters before the graph steps), `.animgraph` version 2 with
  `reference`, `referenceTime` and `space` on Additive layers (aim offsets in model space,
  `addPoseInModelSpace()`), `solveAim()` and `aimAngles()`, `TwoBoneIk::targetJoint`, the
  `AnimationService` functions `setAimTarget()`, `setAimWeight()` and `aimAngles()`, the benchmark
  `animation/aim-300`, the Small Strider's aim in the showcase, and the manual section "Aim".
- Rig and retargeting commands (ANIM-5d): `animation.rig` (the bone and translation mode of every joint of a
  skin), `animation.map_joint` (one override written into the model's import settings sidecar, undoable) and
  `animation.retarget` (how a clip plays on a skeleton), `animation.list` with the source skin of each clip
  and `humanoid` for each skin, and the acceptance transcript `tests/acceptance/animation/retarget.jsonl`.
- The tutorial "Animate a character" gets an aiming step (ANIM-5d): a version 2 `hero.animgraph` with a
  model-space aim layer, an `Aim` on the hero, `setAimTarget()`, `setAimWeight()` and `aimAngles()` in its
  module and an off-hand `TwoBoneIk` with `targetJoint`; the manual describes the Source skin row and the
  dimmed unmapped joints.

### Changed

- The cooked model format is 7 (a rig map per skin and the source skin of each clip) and the import settings
  sidecar is version 3 (`model.skins`): every model imports again once (ANIM-5a).
- The module API version is 22 (`SceneService::fileSize()` and `readFile()` were added; version 21 added
  `AudioService::playMusic()`, `stopMusic()`, `music()`, `blendSnapshot()` and `snapshotWeight()`; version 20 added the surface types of `Collider`, `RaycastHit`, `ShapeCastHit`
  and `ContactEvent`; version 19 added `SettingsService`; version 18 added `SceneService::isReady()`,
  `loadingProgress()`, `loadScene()`, `currentScene()` and `pollEvents()`; version 17 added `ModuleContext::realDeltaSeconds()` and `gameDeltaSeconds()`,
  `SceneService::setPaused()`, `isPaused()`, `setTimeScale()`, `timeScale()`, `find()`, `findAll()` and
  `findTagged()`, version 16 added `CameraService::setFocusDistance()`, `setFocusTarget()` and
  `setAperture()`, version 15 added `DecalService`, version 14 added `AnimationService::setAimTarget()`,
  `setAimWeight()` and `aimAngles()`, version 13 added `CameraService`, version 12 added `AiService`, version 11 added `NavService`, version 10 added `AnimationService::setRagdoll()`,
  version 9 `setLookAtTarget()`, `setIkTarget()` and `setIkWeight()`, version 8 `jointTransform()`, version 7
  `AnimationService`, version 6 `UiService`, `SceneService::requestExit()` and `SaveService`, and `UiService`
  gained `playTransition()` and `transitionProgress()`): game modules built for an earlier version must be
  rebuilt.
- New projects ship the input actions asset `assets/input/game.input` with the actions `ui.navigate`,
  `ui.submit` and `ui.cancel` and their default bindings, named by `settings/input.json`; older projects still
  get the actions at run time.

### Fixed

- Decals that game code spawns through `DecalService` are drawn in the editor's Play mode. Their materials were
  resolved only in the player, so they stayed invisible in the editor's views.
- The sampling noise of soft shadow edges (the sun's and point lights') moves every frame while temporal
  anti-aliasing is on, which now averages it out; it stood still before and left dots in wide penumbrae (SHADOW-4).
- A view drawn again at the same instant (`RenderView::deltaSeconds` 0) looks the same: film grain and
  twinkling stars move with the view's time instead of its frame count, screen-space reflections vary their rays
  per frame only with temporal anti-aliasing, and the editor's Game view passes the running game's time. Captures
  of a paused game no longer depend on how many frames its loads took (the shooter's facility golden was flaky).
- Root motion yaw is the twist about +y of the root joint (swing-twist), not the heading of its forward axis,
  which flipped by 180 degrees in a roll and turned the character around in mid-air.
- The navmesh bake skips sensor bodies (triggers) as it skips Dynamic ones: a trigger volume no longer blocks
  agents or makes a walkable floor in the air, and a body that becomes or stops being a sensor rebuilds its tiles.
- A navmesh baked by `nav.bake` is no longer "stale" in Play mode or the player: the bake reads its sources in
  EntityGuid order instead of handle order, which differs in a World loaded from the scene file. The shooter's
  and the showcase's navmeshes are baked again.
- `makeRagdollProfile()` places and aims the capsules of leaf joints (a head, a foot) in the joint's space; it
  used their model-space bounds as joint-space offsets.
- An asynchronous command started over JSON-RPC or MCP no longer reads a freed permission gate in its later
  frames: `nav.bake` crashed the editor when it set the surface's `data` through a step.
- The editor without a GPU (`--headless --no-gpu`) now makes disabled Entities and their descendants Inactive
  after every change, so `gameui.layout`, `gameui.pick` and the physics queries no longer report disabled
  canvases, elements and bodies there.
- The Inspector no longer warns that a part of a file (`model.gltf#mesh/0`, `#skin/0`, `#animation/<name>`) is a
  missing asset, keeps the **Clear** button of the warning visible below a long path, and checks each file once
  and again after `asset.changed` instead of in every frame, so idle frames with a model selected allocate
  nothing.
