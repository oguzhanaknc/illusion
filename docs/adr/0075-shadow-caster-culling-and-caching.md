# 0075. Shadow cost: casters culled against what the view can see, still casters kept between frames

- Status: Accepted
- Date: 2026-12-25

## Context

The first game made with the engine by its owner (a walled town of about 15 million triangles, no `Terrain`) spends
18 to 22 ms of a frame in the sun's four cascades on a laptop RTX 4070, and 29 to 45 ms once the player's lantern, one
shadowed `PointLight`, is lit. A lower output resolution barely changes these numbers: the cost is geometry. Two
things are wasted:

- **Casters nobody sees the shadow of.** A cascade's box bounds a sphere around its slice of the view, so it is
  several times larger than the slice, and it reaches `casterDistance` towards the light over its whole area. A
  point light draws every caster in its range into all six faces, although a lantern in the player's hand throws
  most of those shadows behind the player.
- **Casters that did nothing since the last frame.** Buildings, rocks and ground do not move, and neither does the
  sun, most of the time.

Options considered for the first:

- **Occlusion culling of casters against the camera's depth** (receiver masks): it also drops shadows that fall on
  hidden surfaces, but the shadow maps are drawn before the depth prepass, the masks need another GPU pass with
  indirect draws per shadow view, and it saves nothing for casters whose shadow is partly seen.
- **Skipping whole cube faces** that miss the view: simple, but a face that is half in the view still draws all of
  its casters.
- **The convex hull of the visible receivers and the light**: exact for a frustum, a dozen planes per light, tested
  with the bounding spheres that the culling Jobs already have.

Options considered for the second:

- **A lower update rate for far cascades**: halves the cost at best, and moving casters stutter in them.
- **Caching whole shadow maps until anything moves**: a cascade moves with every step of the camera.
- **A cached map of the still casters per cascade that scrolls with the camera**: only the strips that come into the
  cascade are drawn, moving casters are drawn on a copy every frame.

## Decision

### Culling (`ShadowSettings::casterCulling`, on by default)

- `directionalCasterVolume()` and `pointCasterVolume()` (`Shadows.hpp`) return the planes of the convex hull of a part
  of the view and the light: the faces of the view part that the light is on the inner side of, and a plane through
  the light and every edge of the outline that the light sees. For a cascade the view part is the range of view
  distances in which `ShadowReceiver.slang` reads it (with the blend into the next cascade); for a point light it is
  the view up to the light's range. While a point light is inside the view, the hull is the view itself.
- A caster is dropped from a shadow view when its bounding sphere, grown by a margin, is outside the hull. The margin
  covers everything the filter reads around a receiver: the widest blocker search, the normal offset, texel rounding
  and the sub-pixel jitter of temporal anti-aliasing. The image is therefore the same bit for bit, which a GPU test
  checks.
- The planes are computed in view space and moved to world space, because the near face of the view is a few
  centimetres wide and loses its direction in world coordinates hundreds of metres from the origin.

### Caching (`ShadowSettings::caching`, on by default)

- Every cascade has a second depth map, larger than the cascade by a sixteenth (8 to 128 texels), addressed by
  light-space texel modulo its size (`ShadowCascadeCache`). When the camera moves, the texels that come in are
  cleared and drawn with every still caster over them; the margin makes that a strip every few frames and not one
  every frame. The frame copies its window into the cascade's layer of the shadow map, so `ShadowReceiver.slang` does
  not know about the cache, and draws the other casters on the copy. Without such casters and without movement
  nothing is copied either.
- Cascades already kept their size and snapped to whole texels, so a cached texel is the texel the cascade would
  have drawn. The depth range is widened by some slack and moves only when it is used up.
- A caster is **still** after 8 frames with the same matrix, mesh, material state and flags. It is then added to the
  caches; a caster that changes or leaves marks its texels, which are cleared and drawn again in the same frame. There
  is no static flag to keep correct: a scene that never heard of caching profits.
- `MeshRenderer::shadowMobility` exists for what the renderer cannot see: a material shader may move or cut its shape
  by time or by a light. `Auto` treats shaders with `worldOffset()` and masked custom shaders as moving; the author
  says `Still` where that is wrong.
- A slowly turning light would invalidate everything in every frame. Cascades therefore follow it in steps of
  `cachedLightStep` (0.002 rad, 0.11 degrees), one per frame, and exactly once it stops. The shadows lag by a few
  hundredths of a degree while the sun moves. When the light turns faster, or the size of the cascades changes
  from frame to frame (a zoom), the frame draws without the caches.
- Cached casters choose the level of detail whose error stays within half a texel; the camera's choice would change
  the cache as the camera moves.
- Point lights are not cached: the light this work was asked for is carried by the player.

## Consequences

- The sun's casters fall to those over the view, and a lantern carried by the player costs its share of the view
  instead of the full sphere around it. The culling Jobs test at most a dozen planes per caster and shadow view
  that passed the frustum test; `render/shadow-caster-volumes-10k` sets the budget.
- Vertices that `worldOffset()` moves out of a Mesh's bounds could already disappear from the camera's image; with
  the tighter volumes their shadows disappear in the same places. Bounds must hold the movement.
- While nothing changes, the sun's shadows cost no geometry. A walk draws the strips; a jump of the camera, or the
  first frame after a zoom, draws all casters of all cascades once, which costs more than a frame without caching
  because the caches are not limited to the view.
- One more depth map per cascade: 76 MB for the default four of 2048 texels.
- Shadows that a material shader changes by itself under `ShadowMobility::Still` go stale; the manual says so.
- `MeshRenderer` gained a field, so the module API version is 27 and modules are rebuilt.
- The margins repeat constants of `ShadowReceiver.slang` in `SceneRenderer.cpp`; a filter change must update both.
- Shadow views no longer hold every caster in reach of the light, so nothing else may sample them for points outside
  the view.
