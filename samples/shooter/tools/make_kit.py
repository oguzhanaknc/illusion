"""Writes the shooter's level kit (ADR 0069): assets:/models/kit.gltf, the procedural geometry of both missions,
and assets:/textures/signs.png, the atlas of the facility's sign and floor-marking decals.

Every piece is bevelled or built of logs, planks, ribs and trims rather than plain boxes, with UVs in metres
(one texture repeat per TILE metres) and tangents, so the textured materials of the fetched packs (the
`materials` of assets/mapping.json) tile at a real-world scale. Each node of kit.gltf is one piece in one
material, named "<piece>.<slot>" (slots: wood, bark, metal, roof, stone, concrete, cladding, glass, soil,
grass, rock, asphalt, gravel, foliage, paint); make_scene.py places them by `kit.gltf#node/<name>` with the
material of their slot. The colliders of the levels stay the boxes of make_scene.py, so gameplay, navmeshes
and the autoplay tracks do not depend on this geometry.

The outpost: a forest valley at sunset (a heightfield whose floor is flat where the missions are played and
which rises into wooded hills), a log palisade, a lookout tower, two cabins with plank walls, trims and
corrugated roofs, crates, a lattice radio mast, sandbags, barrels, fences, lamp posts, a fire pit and low-poly
pines for the woods. The facility: an industrial compound at night (asphalt yard, gravel outside), concrete
panel walls with pilasters and a wire overhang, clad buildings with lit window strips, a hangar with a
vaulted roof, jersey barriers, pipes on racks and an overhead bridge, catwalks, lamp posts, shipping
containers, a parked truck and distant chimneys. Run it from anywhere, with the Python standard library only:

    python samples/shooter/tools/make_kit.py
"""

import json
import math
import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import make_scene as layout  # noqa: E402
from make_assets import Gltf  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent / "assets"
KIT = "assets:/models/kit.gltf"
SIGNS = "assets:/textures/signs.png"
MARKS_SHADER = "assets:/shaders/ground.shader"
TILE = 2.0  # metres per texture repeat on walls, props and trims
GROUND_TILE = 4.0  # metres per texture repeat on the ground
SIGN_COLUMNS, SIGN_ROWS = 4, 2  # the atlas of signs.png; Decal::variant picks a cell, row by row
SIGN_CELL = (128, 64)


class Rng:
    """A small deterministic generator (xorshift32), the same on every platform."""

    def __init__(self, seed):
        self.state = (seed * 2654435761) & 0xFFFFFFFF or 1

    def next(self):
        x = self.state
        x ^= (x << 13) & 0xFFFFFFFF
        x ^= x >> 17
        x ^= (x << 5) & 0xFFFFFFFF
        self.state = x
        return x / 4294967296.0

    def range(self, low, high):
        return low + (high - low) * self.next()


def sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def add(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def mul(a, s):
    return (a[0] * s, a[1] * s, a[2] * s)


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def normalize(a):
    length = math.sqrt(dot(a, a))
    return (a[0] / length, a[1] / length, a[2] / length) if length > 1e-12 else (0.0, 1.0, 0.0)


class Mesh:
    """Triangles of one piece in one material: flat faces with box-projected UVs, and smooth strips."""

    def __init__(self):
        self.positions, self.normals, self.uvs, self.indices = [], [], [], []
        self.offset, self.yaw = (0.0, 0.0, 0.0), 0.0

    def place(self, offset=(0.0, 0.0, 0.0), yaw=0.0):
        """Later geometry is turned by @p yaw (radians about +y) and moved by @p offset."""
        self.offset, self.yaw = offset, yaw
        return self

    def _point(self, p):
        c, s = math.cos(self.yaw), math.sin(self.yaw)
        return (p[0] * c + p[2] * s + self.offset[0], p[1] + self.offset[1], -p[0] * s + p[2] * c + self.offset[2])

    def _direction(self, d):
        c, s = math.cos(self.yaw), math.sin(self.yaw)
        return (d[0] * c + d[2] * s, d[1], -d[0] * s + d[2] * c)

    def vertex(self, p, n, uv):
        self.positions.append(self._point(p))
        self.normals.append(normalize(self._direction(n)))
        self.uvs.append(uv)
        return len(self.positions) - 1

    def poly(self, points, outward, tile=TILE):
        """A flat convex polygon facing @p outward, its UVs projected on the plane of its main axis."""
        normal = normalize(cross(sub(points[1], points[0]), sub(points[2], points[0])))
        if dot(normal, outward) < 0.0:
            points = points[::-1]
            normal = mul(normal, -1.0)
        world = [self._point(p) for p in points]
        n = self._direction(normal)
        axis = max(range(3), key=lambda i: abs(n[i]))
        u_axis, v_axis = {0: (2, 1), 1: (0, 2), 2: (0, 1)}[axis]
        flip = -1.0 if (axis == 0 and n[0] < 0) or (axis == 2 and n[2] > 0) else 1.0
        base = len(self.positions)
        for p, w in zip(points, world):
            self.positions.append(w)
            self.normals.append(n)
            self.uvs.append((flip * w[u_axis] / tile, -w[v_axis] / tile))
        for i in range(1, len(points) - 1):
            self.indices += [base, base + i, base + i + 1]

    def box(self, low, high, bevel=0.0, tile=TILE):
        """A box from @p low to @p high whose edges are chamfered by @p bevel metres (below 2.5 cm: sharp); a
        box standing on the ground (low y at most 0) has no bottom face."""
        b = min(bevel, *(0.49 * (h - lo) for lo, h in zip(low, high))) if bevel >= 0.025 else 0.0
        centre = mul(add(low, high), 0.5)

        def corner(signs, inset):
            return tuple((high[i] if signs[i] > 0 else low[i]) - signs[i] * inset[i] for i in range(3))

        for axis in range(3):
            for sign in (-1, 1):
                others = [i for i in range(3) if i != axis]
                quad = []
                for su, sv in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                    signs = [0, 0, 0]
                    signs[axis], signs[others[0]], signs[others[1]] = sign, su, sv
                    inset = [b, b, b]
                    inset[axis] = 0.0
                    quad.append(corner(signs, inset))
                outward = [0.0, 0.0, 0.0]
                outward[axis] = float(sign)
                if axis != 1 or sign > 0 or low[1] > 0.0:
                    self.poly(quad, tuple(outward), tile)
        if b <= 0.0:
            return
        for axis in range(3):  # the edges along axis
            a, c = [i for i in range(3) if i != axis]
            for sa in (-1, 1):
                for sc in (-1, 1):
                    quad = []
                    for along, (ia, ic) in ((-1, (0, b)), (-1, (b, 0)), (1, (b, 0)), (1, (0, b))):
                        signs = [0, 0, 0]
                        signs[axis], signs[a], signs[c] = along, sa, sc
                        inset = [0.0, 0.0, 0.0]
                        inset[axis], inset[a], inset[c] = b, ia, ic
                        quad.append(corner(signs, inset))
                    self.poly(quad, sub(quad[0], centre), tile)
        for sx in (-1, 1):
            for sy in (-1, 1):
                for sz in (-1, 1):
                    signs = (sx, sy, sz)
                    tri = [corner(signs, [b if i == j else 0.0 for i in range(3)]) for j in range(3)]
                    self.poly(tri, sub(tri[0], centre), tile)

    def tube(self, start, end, radius, sides=8, end_radius=None, caps=True, tile=TILE):
        """A smooth cylinder (or a cone with @p end_radius) from @p start to @p end."""
        r1 = radius if end_radius is None else end_radius
        axis = sub(end, start)
        length = math.sqrt(dot(axis, axis))
        w = normalize(axis)
        u = normalize(cross(w, (0.0, 1.0, 0.0) if abs(w[1]) < 0.9 else (1.0, 0.0, 0.0)))
        v = cross(w, u)
        slope = (radius - r1) / length if length > 0 else 0.0
        ring = []
        for k in range(sides + 1):
            angle = 2.0 * math.pi * k / sides
            d = add(mul(u, math.cos(angle)), mul(v, math.sin(angle)))
            n = normalize(add(d, mul(w, slope)))
            uu = (k / sides) * 2.0 * math.pi * max(radius, r1) / tile
            bottom = self.vertex(add(start, mul(d, radius)), n, (uu, 0.0))
            top = self.vertex(add(end, mul(d, r1)), n, (uu, -length / tile))
            ring.append((bottom, top))
        for k in range(sides):
            (b0, t0), (b1, t1) = ring[k], ring[k + 1]
            self.indices += [b0, b1, t1, b0, t1, t0]
        if caps:
            for centre, r, outward in ((start, radius, mul(w, -1.0)), (end, r1, w)):
                if r > 1e-4:
                    points = [add(centre, mul(add(mul(u, math.cos(2 * math.pi * k / sides)),
                                                  mul(v, math.sin(2 * math.pi * k / sides))), r))
                              for k in range(sides)]
                    self.poly(points, outward, tile)

    def merge(self, other):
        base = len(self.positions)
        self.positions += other.positions
        self.normals += other.normals
        self.uvs += other.uvs
        self.indices += [base + i for i in other.indices]

    def tangents(self):
        """Per-vertex tangents (xyz and the bitangent sign) from the UVs."""
        acc = [[0.0, 0.0, 0.0] for _ in self.positions]
        bacc = [[0.0, 0.0, 0.0] for _ in self.positions]
        for t in range(0, len(self.indices), 3):
            i0, i1, i2 = self.indices[t:t + 3]
            e1, e2 = sub(self.positions[i1], self.positions[i0]), sub(self.positions[i2], self.positions[i0])
            du1, dv1 = self.uvs[i1][0] - self.uvs[i0][0], self.uvs[i1][1] - self.uvs[i0][1]
            du2, dv2 = self.uvs[i2][0] - self.uvs[i0][0], self.uvs[i2][1] - self.uvs[i0][1]
            det = du1 * dv2 - du2 * dv1
            if abs(det) < 1e-12:
                continue
            r = 1.0 / det
            tangent = mul(sub(mul(e1, dv2), mul(e2, dv1)), r)
            bitangent = mul(sub(mul(e2, du1), mul(e1, du2)), r)
            for i in (i0, i1, i2):
                for k in range(3):
                    acc[i][k] += tangent[k]
                    bacc[i][k] += bitangent[k]
        out = []
        for n, t, b in zip(self.normals, acc, bacc):
            t = sub(tuple(t), mul(n, dot(n, tuple(t))))
            if dot(t, t) < 1e-12:
                t = cross(n, (0.0, 0.0, 1.0)) if abs(n[2]) < 0.9 else cross(n, (1.0, 0.0, 0.0))
            t = normalize(t)
            sign = -1.0 if dot(cross(n, t), tuple(b)) < 0.0 else 1.0
            out.append((t[0], t[1], t[2], sign))
        return out


# --- Terrain ------------------------------------------------------------------------------------------------

def value_noise(x, z, seed):
    """Smooth value noise in [0, 1] on a unit lattice."""
    def lattice(ix, iz):
        h = (ix * 374761393 + iz * 668265263 + seed * 2147483647) & 0xFFFFFFFF
        h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
        return ((h ^ (h >> 16)) & 0xFFFF) / 65535.0

    ix, iz = math.floor(x), math.floor(z)
    fx, fz = x - ix, z - iz
    sx, sz = fx * fx * (3 - 2 * fx), fz * fz * (3 - 2 * fz)
    top = lattice(ix, iz) + (lattice(ix + 1, iz) - lattice(ix, iz)) * sx
    bottom = lattice(ix, iz + 1) + (lattice(ix + 1, iz + 1) - lattice(ix, iz + 1)) * sx
    return top + (bottom - top) * sz


def fbm(x, z, seed, octaves=4):
    total, amplitude, frequency, norm = 0.0, 1.0, 1.0, 0.0
    for octave in range(octaves):
        total += amplitude * value_noise(x * frequency, z * frequency, seed + octave * 17)
        norm += amplitude
        amplitude *= 0.5
        frequency *= 2.0
    return total / norm


def smoothstep(edge0, edge1, x):
    t = min(max((x - edge0) / (edge1 - edge0), 0.0), 1.0)
    return t * t * (3.0 - 2.0 * t)


class Terrain:
    """A heightfield that is flat (y = 0) over the playable rectangle and rises into hills beyond it."""

    def __init__(self, centre, half, margin, ramp, low, high, seed, size, cells):
        self.centre, self.half, self.margin, self.ramp = centre, half, margin, ramp
        self.low, self.high, self.seed, self.size, self.cells = low, high, seed, size, cells

    def outside(self, x, z):
        """Metres from (x, z) to the flat rectangle and its margin; 0 inside."""
        dx = max(abs(x - self.centre[0]) - self.half[0] - self.margin, 0.0)
        dz = max(abs(z - self.centre[1]) - self.half[1] - self.margin, 0.0)
        return math.hypot(dx, dz)

    def height(self, x, z):
        d = self.outside(x, z)
        if d <= 0.0:
            return 0.0
        hills = self.low + (self.high - self.low) * fbm(x / 70.0, z / 70.0, self.seed)
        detail = 1.5 * (fbm(x / 9.0, z / 9.0, self.seed + 5) - 0.5)
        return smoothstep(0.0, self.ramp, d) * hills + smoothstep(0.0, 6.0, d) * detail

    def slope(self, x, z):
        e = 1.0
        gx = (self.height(x + e, z) - self.height(x - e, z)) / (2 * e)
        gz = (self.height(x, z + e) - self.height(x, z - e)) / (2 * e)
        return math.hypot(gx, gz)

    def meshes(self, classify):
        """One mesh per ground slot: classify(x, z, height, slope) names the slot of each cell."""
        n = self.cells
        step = self.size / n
        x0, z0 = self.centre[0] - self.size / 2, self.centre[1] - self.size / 2
        grid = [[(x0 + i * step, z0 + j * step) for i in range(n + 1)] for j in range(n + 1)]
        heights = [[self.height(x, z) for x, z in row] for row in grid]
        meshes = {}
        for j in range(n):
            for i in range(n):
                cx, cz = x0 + (i + 0.5) * step, z0 + (j + 0.5) * step
                slot = classify(cx, cz, self.height(cx, cz), self.slope(cx, cz))
                mesh, shared = meshes.setdefault(slot, (Mesh(), {}))
                corners = []
                for di, dj in ((0, 0), (1, 0), (1, 1), (0, 1)):
                    key = (i + di, j + dj)
                    if key not in shared:
                        x, z = grid[j + dj][i + di]
                        h = heights[j + dj][i + di]
                        nx = (self.height(x - 1, z) - self.height(x + 1, z)) / 2.0
                        nz = (self.height(x, z - 1) - self.height(x, z + 1)) / 2.0
                        shared[key] = mesh.vertex((x, h, z), (nx, 1.0, nz), (x / GROUND_TILE, -z / GROUND_TILE))
                    corners.append(shared[key])
                a, b, c, d = corners
                mesh.indices += [a, d, c, a, c, b]
        return {slot: mesh for slot, (mesh, _) in meshes.items()}


OUTPOST_TERRAIN = Terrain(centre=layout.OUTPOST_GROUND[0], half=layout.OUTPOST_GROUND[1], margin=2.0, ramp=45.0,
                          low=6.0, high=26.0, seed=7, size=400.0, cells=84)
FACILITY_TERRAIN = Terrain(centre=layout.FACILITY_GROUND[0], half=layout.FACILITY_GROUND[1], margin=2.0,
                           ramp=60.0, low=1.0, high=7.0, seed=21, size=400.0, cells=64)


def outpost_ground(x, z, height, slope):
    inside = (abs(x) < layout.OUTPOST_HALF_WIDTH + 1.0 and layout.OUTPOST_BACK - 1.0 < z < layout.OUTPOST_FRONT + 1.0)
    road = abs(x) < 4.5 + 0.12 * max(z - layout.OUTPOST_FRONT, 0.0) and z > layout.OUTPOST_FRONT - 1.0 and z < 40.0
    if slope > 0.55:
        return "rock"
    if inside or road:
        return "soil"
    return "grass"


def facility_ground(x, z, height, slope):
    inside = (abs(x) < layout.FACILITY_HALF_WIDTH + 0.5 and layout.FACILITY_BACK - 0.5 < z < layout.FACILITY_FRONT + 0.5)
    apron = abs(x) < 7.0 and layout.FACILITY_FRONT <= z < 34.0
    if inside or apron:
        return "asphalt"
    return "gravel"


# --- Outpost pieces -----------------------------------------------------------------------------------------

def palisade(length, height, seed):
    """A wall of sharpened logs along x, centred on the origin, standing on y = 0, with two rails behind."""
    bark, wood = Mesh(), Mesh()
    rng = Rng(seed)
    count = max(2, int(length / 0.34))
    for k in range(count):
        x = -length / 2 + (k + 0.5) * length / count
        r = rng.range(0.15, 0.19)
        h = height + rng.range(-0.25, 0.3)
        lean = (rng.range(-0.04, 0.04), 0.0, rng.range(-0.03, 0.03))
        base = (x, -0.3, 0.0)
        top = (x + lean[0], h, lean[2])
        bark.tube(base, top, r, sides=7, caps=False)
        wood.tube(top, add(top, (0.0, 0.45, 0.0)), r, sides=7, end_radius=0.02, caps=False)
    for y in (0.7, height - 0.6):
        wood.box((-length / 2, y - 0.09, -0.36), (length / 2, y + 0.09, -0.18), bevel=0.03)
    return {"bark": bark, "wood": wood}


def gate():
    """Two thick posts beside the outpost gate and a beam with a sign board over it."""
    bark, wood, metal = Mesh(), Mesh(), Mesh()
    half = layout.GATE_HALF_WIDTH + 0.3
    for x in (-half, half):
        bark.tube((x, -0.3, 0.0), (x, 4.9, 0.0), 0.32, sides=10)
    bark.tube((-half - 0.6, 4.55, 0.0), (half + 0.6, 4.55, 0.0), 0.24, sides=8)
    wood.box((-1.6, 3.55, 0.12), (1.6, 4.25, 0.24), bevel=0.04)
    for x in (-1.2, 1.2):
        metal.box((x - 0.03, 4.25, 0.15), (x + 0.03, 4.55, 0.21))
    return {"bark": bark, "wood": wood, "metal": metal}


def cabin(width, height, depth, roof_rise, door_side=1, windows=2):
    """A plank cabin of the size of its collider (width x height x depth, centred, on y = 0): a stone plinth,
    walls of horizontal planks, corner posts, door and window frames, and a corrugated pitched roof."""
    wood, trim, roof, stone, glass = Mesh(), Mesh(), Mesh(), Mesh(), Mesh()
    hw, hd = width / 2, depth / 2
    stone.box((-hw - 0.08, 0.0, -hd - 0.08), (hw + 0.08, 0.3, hd + 0.08), bevel=0.05)
    plank = 0.24
    y = 0.3
    while y < height - 0.01:
        top = min(y + plank, height)
        wood.box((-hw, y, -hd), (hw, top - 0.015, hd), bevel=0.02)
        y = top
    for sx in (-1, 1):
        for sz in (-1, 1):
            trim.box((sx * hw - 0.13, 0.3, sz * hd - 0.13), (sx * hw + 0.13, height + 0.05, sz * hd + 0.13),
                     bevel=0.03)
    trim.box((-hw - 0.1, height - 0.05, -hd - 0.1), (hw + 0.1, height + 0.12, hd + 0.1), bevel=0.03)
    z = door_side * (hd + 0.02)
    trim.box((-0.62, 0.3, z - 0.07), (-0.5, 2.35, z + 0.07), bevel=0.02)
    trim.box((0.5, 0.3, z - 0.07), (0.62, 2.35, z + 0.07), bevel=0.02)
    trim.box((-0.62, 2.35, z - 0.07), (0.62, 2.5, z + 0.07), bevel=0.02)
    trim.box((-0.5, 0.3, z - 0.04), (0.5, 2.35, z + 0.02 * door_side), bevel=0.01)
    for k in range(windows):
        x = -hw + (k + 1) * width / (windows + 1)
        if abs(x) < 1.0:
            x += 1.6 if x >= 0 else -1.6
        for zz in (hd + 0.02, -hd - 0.02):
            glass.box((x - 0.5, 1.3, zz - 0.02), (x + 0.5, 2.1, zz + 0.02))
            trim.box((x - 0.6, 1.22, zz - 0.06), (x + 0.6, 1.3, zz + 0.06), bevel=0.01)
            trim.box((x - 0.6, 2.1, zz - 0.06), (x + 0.6, 2.18, zz + 0.06), bevel=0.01)
            trim.box((x - 0.6, 1.3, zz - 0.06), (x - 0.5, 2.1, zz + 0.06), bevel=0.01)
            trim.box((x + 0.5, 1.3, zz - 0.06), (x + 0.6, 2.1, zz + 0.06), bevel=0.01)
    over = 0.45
    ridges = max(8, int((width + 2 * over) / 0.18))
    for side in (-1, 1):
        for k in range(ridges):
            x0 = -hw - over + k * (width + 2 * over) / ridges
            x1 = x0 + (width + 2 * over) / ridges
            dip = 0.03 if k % 2 else 0.0
            eave = (side * (hd + over), height + 0.12 - over * roof_rise / hd + dip)
            ridge = (0.0, height + 0.12 + roof_rise + dip)
            quad = [(x0, eave[1], eave[0]), (x1, eave[1], eave[0]), (x1, ridge[1], ridge[0]), (x0, ridge[1], ridge[0])]
            roof.poly(quad, (0.0, 1.0, side * 0.5))
            roof.poly(quad, (0.0, -1.0, -side * 0.5))
    for x in (-hw, hw):
        trim.poly([(x, height + 0.12, -hd), (x, height + 0.12, hd), (x, height + 0.12 + roof_rise, 0.0)],
                  (x, 0.0, 0.0))
    return {"wood": wood, "metal": trim, "roof": roof, "stone": stone, "glass": glass}


def watchtower(half):
    """A lookout of the size of its collider: a plank-clad base room, posts, a railed platform and a roof."""
    wx, hy, wz = half
    height = 2 * hy
    parts = cabin(2 * wx, height * 0.55, 2 * wz, 0.0, windows=0)
    del parts["roof"]
    bark, wood, roof = Mesh(), Mesh(), Mesh()
    base = height * 0.55
    for sx in (-1, 1):
        for sz in (-1, 1):
            bark.tube((sx * (wx + 0.1), -0.3, sz * (wz + 0.1)), (sx * (wx - 0.05), height + 0.6, sz * (wz - 0.05)),
                      0.14, sides=8)
    wood.box((-wx - 0.4, base, -wz - 0.4), (wx + 0.4, base + 0.15, wz + 0.4), bevel=0.03)
    for y in (base + 0.55, base + 1.05):
        for sx, sz, lx, lz in ((0, -1, wx + 0.4, 0.04), (0, 1, wx + 0.4, 0.04), (-1, 0, 0.04, wz + 0.4),
                               (1, 0, 0.04, wz + 0.4)):
            cx, cz = sx * (wx + 0.36), sz * (wz + 0.36)
            wood.box((cx - lx, y, cz - lz), (cx + lx, y + 0.1, cz + lz), bevel=0.02)
    peak = height + 1.6
    eave = height + 0.6
    corners = [(-wx - 0.7, eave, -wz - 0.7), (wx + 0.7, eave, -wz - 0.7), (wx + 0.7, eave, wz + 0.7),
               (-wx - 0.7, eave, wz + 0.7)]
    for k in range(4):
        tri = [corners[k], corners[(k + 1) % 4], (0.0, peak, 0.0)]
        roof.poly(tri, (tri[0][0] + tri[1][0], 1.0, tri[0][2] + tri[1][2]))
        roof.poly(tri, (-(tri[0][0] + tri[1][0]), -1.0, -(tri[0][2] + tri[1][2])))
    parts["bark"], parts["wood"], parts["roof"] = bark, parts["wood"], roof
    parts["wood"].merge(wood)
    return parts


def crate(half, seed):
    """A military crate exactly filling its collider: bevelled planks, framed edges, metal corners."""
    wood, metal = Mesh(), Mesh()
    hx, hy, hz = half
    wood.box((-hx + 0.03, 0.0, -hz + 0.03), (hx - 0.03, 2 * hy, hz - 0.03), bevel=0.02)
    t = 0.06
    for y in (0.0, 2 * hy - t):
        for sz in (-1, 1):
            wood.box((-hx, y, sz * hz - t * (sz > 0)), (hx, y + t, sz * hz + t * (sz < 0)), bevel=0.012)
        for sx in (-1, 1):
            wood.box((sx * hx - t * (sx > 0), y, -hz), (sx * hx + t * (sx < 0), y + t, hz), bevel=0.012)
    for sx in (-1, 1):
        for sz in (-1, 1):
            wood.box((sx * hx - t * (sx > 0), 0.0, sz * hz - t * (sz > 0)),
                     (sx * hx + t * (sx < 0), 2 * hy, sz * hz + t * (sz < 0)), bevel=0.012)
            for y in (0.0, 2 * hy - 0.1):
                metal.box((sx * hx - 0.1 * (sx > 0) - 0.005, y - 0.005, sz * hz - 0.1 * (sz > 0) - 0.005),
                          (sx * hx + 0.1 * (sx < 0) + 0.005, y + 0.105, sz * hz + 0.1 * (sz < 0) + 0.005))
    return {"wood": wood, "metal": metal}


def radio_mast(height):
    """A lattice mast with braces, platforms, an antenna and a dish."""
    metal, paint = Mesh(), Mesh()
    w = 0.38
    legs = [(-w, -w), (w, -w), (w, w), (-w, w)]
    sections = int(height / 1.2)
    for k, (x, z) in enumerate(legs):
        metal.tube((x, 0.0, z), (x * 0.55, height, z * 0.55), 0.035, sides=6, caps=False)
    for s in range(sections):
        y0, y1 = s * height / sections, (s + 1) * height / sections
        f0, f1 = 1 - 0.45 * y0 / height, 1 - 0.45 * y1 / height
        mesh = paint if s % 2 == 0 else metal
        for k in range(4):
            (ax, az), (bx, bz) = legs[k], legs[(k + 1) % 4]
            mesh.tube((ax * f0, y0, az * f0), (bx * f1, y1, bz * f1), 0.018, sides=4, caps=False)
            mesh.tube((ax * f1, y1, az * f1), (bx * f1, y1, bz * f1), 0.018, sides=4, caps=False)
    metal.box((-0.5, 4.2, -0.5), (0.5, 4.3, 0.5), bevel=0.02)
    metal.tube((0.0, height, 0.0), (0.0, height + 2.2, 0.0), 0.03, sides=6)
    paint.tube((0.25, height - 1.4, 0.32), (0.25, height - 1.4, 0.62), 0.38, end_radius=0.05, sides=12)
    metal.box((-0.25, 0.0, -0.25), (0.25, 0.3, 0.25), bevel=0.04)
    return {"metal": metal, "paint": paint}


def sandbags(length, rows=3):
    """A low wall of sandbags along x, staggered row by row."""
    mesh = Mesh()
    bag, height = 0.62, 0.2
    for row in range(rows):
        shift = (row % 2) * bag / 2
        count = int(length / bag)
        for k in range(count):
            x = -length / 2 + shift + k * bag
            if x + bag > length / 2 + 0.01:
                continue
            y = row * (height - 0.03)
            mesh.box((x + 0.02, y, -0.22 + 0.04 * row), (x + bag - 0.02, y + height, 0.22 - 0.04 * row),
                     bevel=0.07)
    return {"cloth": mesh}


def barrel():
    """An oil drum: a cylinder with two rolling hoops and a rim."""
    paint, metal = Mesh(), Mesh()
    paint.tube((0.0, 0.0, 0.0), (0.0, 0.88, 0.0), 0.29, sides=16)
    for y in (0.29, 0.59):
        metal.tube((0.0, y - 0.015, 0.0), (0.0, y + 0.015, 0.0), 0.3, sides=16, caps=False)
    metal.tube((0.0, 0.86, 0.0), (0.0, 0.9, 0.0), 0.295, sides=16, caps=False)
    return {"paint": paint, "metal": metal}


def fence(length):
    """A rough post-and-rail fence along x."""
    mesh = Mesh()
    posts = max(2, int(length / 2.4) + 1)
    rng = Rng(int(length * 10))
    for k in range(posts):
        x = -length / 2 + k * length / (posts - 1)
        mesh.tube((x, -0.2, 0.0), (x + rng.range(-0.05, 0.05), 1.25, rng.range(-0.04, 0.04)), 0.07, sides=6)
    rails = Mesh()
    for y in (0.45, 1.0):
        sag = rng.range(-0.03, 0.03)
        rails.box((-length / 2, y - 0.06 + sag, 0.06), (length / 2, y + 0.06 + sag, 0.15), bevel=0.03)
    return {"bark": mesh, "fence": rails}


def grass_patch(seed, size=3.0, clumps=14):
    """Clumps of grass blades over a @p size metre square: thin double-sided triangles that lean out from each
    clump's centre, green ones and a few dry ones, their normals bent up so that they light like a meadow."""
    green, dry = Mesh(), Mesh()
    rng = Rng(seed)
    for _ in range(clumps):
        cx, cz = rng.range(-size / 2, size / 2), rng.range(-size / 2, size / 2)
        for _ in range(int(rng.range(7, 13))):
            mesh = dry if rng.next() < 0.2 else green
            angle = rng.range(0.0, 2.0 * math.pi)
            lean = rng.range(0.05, 0.25)
            height = rng.range(0.22, 0.55)
            dx, dz = math.cos(angle), math.sin(angle)
            bx, bz = cx + dx * rng.range(0.0, 0.08), cz + dz * rng.range(0.0, 0.08)
            width = rng.range(0.025, 0.045)
            up = normalize((dx * 0.3, 1.0, dz * 0.3))
            base = len(mesh.positions)
            mesh.vertex((bx - dz * width, -0.02, bz + dx * width), up, (0.0, 0.0))
            mesh.vertex((bx + dz * width, -0.02, bz - dx * width), up, (1.0, 0.0))
            mesh.vertex((bx + dx * lean * height * 2.0, height, bz + dz * lean * height * 2.0), up, (0.5, 1.0))
            mesh.indices += [base, base + 1, base + 2]
    return {"blades": green, "dry": dry}


def lamp_post():
    """A wooden pole with an arm and a lantern; the light sits at (0.55, 3.55, 0)."""
    bark, metal, glass = Mesh(), Mesh(), Mesh()
    bark.tube((0.0, -0.3, 0.0), (0.0, 4.1, 0.0), 0.11, sides=8)
    bark.tube((0.0, 3.85, 0.0), (0.7, 3.95, 0.0), 0.05, sides=6)
    metal.box((0.43, 3.68, -0.12), (0.67, 3.74, 0.12), bevel=0.01)
    metal.tube((0.55, 3.74, 0.0), (0.55, 3.95, 0.0), 0.015, sides=4, caps=False)
    glass.box((0.47, 3.4, -0.08), (0.63, 3.68, 0.08))
    metal.tube((0.55, 3.32, 0.0), (0.55, 3.4, 0.0), 0.1, end_radius=0.07, sides=8)
    return {"bark": bark, "metal": metal, "glass": glass}


def fire_pit():
    """A ring of stones round charred logs; the embers glow."""
    stone, glass, bark = Mesh(), Mesh(), Mesh()
    for k in range(10):
        a = 2 * math.pi * k / 10
        x, z = 0.7 * math.cos(a), 0.7 * math.sin(a)
        stone.place((x, 0.0, z), a).box((-0.14, 0.0, -0.11), (0.14, 0.22, 0.11), bevel=0.06)
    for k in range(4):
        a = 2 * math.pi * k / 4 + 0.4
        bark.tube((0.45 * math.cos(a), 0.05, 0.45 * math.sin(a)), (0.0, 0.35, 0.0), 0.06, sides=6)
    glass.box((-0.3, 0.0, -0.3), (0.3, 0.08, 0.3), bevel=0.04)
    return {"stone": stone, "glass": glass, "bark": bark}


def pine(seed):
    """A low-poly pine for the woods around the levels: a tapered trunk and stacked foliage cones."""
    bark, foliage = Mesh(), Mesh()
    rng = Rng(seed)
    height = rng.range(9.0, 14.0)
    bark.tube((0.0, -0.3, 0.0), (0.0, height * 0.7, 0.0), 0.28, end_radius=0.1, sides=7, caps=False)
    tiers = 5
    for k in range(tiers):
        y0 = height * (0.25 + 0.15 * k)
        radius = (2.6 - 0.42 * k) * rng.range(0.9, 1.1)
        foliage.tube((0.0, y0, 0.0), (0.0, y0 + height * 0.3, 0.0), radius, end_radius=0.05, sides=9)
    return {"bark": bark, "foliage": foliage}


def log_pile():
    """Stacked logs to dress walls and corners."""
    bark = Mesh()
    for row, count in enumerate((4, 3, 2)):
        for k in range(count):
            x = (k - (count - 1) / 2) * 0.36
            bark.tube((x, 0.17 + row * 0.3, -1.1), (x, 0.17 + row * 0.3, 1.1), 0.17, sides=8)
    return {"bark": bark}


# --- Facility pieces ----------------------------------------------------------------------------------------

def concrete_wall(length, height):
    """Precast concrete panels along x with pilasters, a coping and a sloped wire overhang on the outside (+z)."""
    concrete, metal = Mesh(), Mesh()
    panels = max(1, round(length / 4.0))
    step = length / panels
    for k in range(panels):
        x0 = -length / 2 + k * step
        concrete.box((x0 + 0.02, 0.0, -0.15), (x0 + step - 0.02, height - 0.25, 0.15), bevel=0.03)
    for k in range(panels + 1):
        x = -length / 2 + k * step
        concrete.box((x - 0.22, 0.0, -0.28), (x + 0.22, height, 0.28), bevel=0.05)
        metal.tube((x, height, 0.2), (x, height + 0.55, 0.7), 0.03, sides=5)
    concrete.box((-length / 2, height - 0.25, -0.2), (length / 2, height - 0.05, 0.2), bevel=0.04)
    for k in range(4):
        t = (k + 1) / 4
        metal.tube((-length / 2, height + 0.55 * t, 0.2 + 0.5 * t), (length / 2, height + 0.55 * t, 0.2 + 0.5 * t),
                   0.008, sides=4, caps=False)
    return {"concrete": concrete, "metal": metal}


def industrial(width, height, depth, door_side=1, door_width=3.2, roof="flat", seed=1):
    """A clad industrial building filling its collider: a concrete plinth, ribbed cladding, steel corner columns,
    a parapet, a roller door, lit window strips and roof units; `roof` "vault" vaults it like a hangar."""
    cladding, metal, concrete, glass, lit = Mesh(), Mesh(), Mesh(), Mesh(), Mesh()
    hw, hd = width / 2, depth / 2
    concrete.box((-hw - 0.1, 0.0, -hd - 0.1), (hw + 0.1, 0.45, hd + 0.1), bevel=0.05)
    rib = 0.3
    for offset, length, axis in ((hd, width, 0), (-hd, width, 0), (hw, depth, 2), (-hw, depth, 2)):
        count = int(length / rib)
        outward = 1.0 if offset > 0 else -1.0
        profile = []
        for k in range(count):
            u = -length / 2 + k * length / count
            profile += [(u, 0.04), (u + rib * 0.1, 0.08), (u + rib * 0.45, 0.08), (u + rib * 0.55, 0.04)]
        profile.append((length / 2, 0.04))
        for (u0, d0), (u1, d1) in zip(profile, profile[1:]):
            if axis == 0:
                quad = [(u0, 0.45, offset + outward * d0), (u1, 0.45, offset + outward * d1),
                        (u1, height, offset + outward * d1), (u0, height, offset + outward * d0)]
                cladding.poly(quad, (-(d1 - d0), 0.0, outward * (u1 - u0)))
            else:
                quad = [(offset + outward * d0, 0.45, u0), (offset + outward * d1, 0.45, u1),
                        (offset + outward * d1, height, u1), (offset + outward * d0, height, u0)]
                cladding.poly(quad, (outward * (u1 - u0), 0.0, -(d1 - d0)))
    cladding.box((-hw + 0.08, height - 0.3, -hd + 0.08), (hw - 0.08, height - 0.05, hd - 0.08))
    for sx in (-1, 1):
        for sz in (-1, 1):
            metal.box((sx * hw - 0.18, 0.45, sz * hd - 0.18), (sx * hw + 0.18, height + 0.35, sz * hd + 0.18),
                      bevel=0.02)
    metal.box((-hw - 0.12, height, -hd - 0.12), (hw + 0.12, height + 0.35, -hd + 0.12), bevel=0.02)
    metal.box((-hw - 0.12, height, hd - 0.12), (hw + 0.12, height + 0.35, hd + 0.12), bevel=0.02)
    metal.box((-hw - 0.12, height, -hd), (-hw + 0.12, height + 0.35, hd), bevel=0.02)
    metal.box((hw - 0.12, height, -hd), (hw + 0.12, height + 0.35, hd), bevel=0.02)
    # The roller door on the side facing door_side (+x or -x), its frame, and a window strip on the others.
    dx = door_side * (hw + 0.09)
    door_height = min(4.2, height - 1.0)
    metal.box((dx - 0.06, 0.45, -door_width / 2 - 0.2), (dx + 0.06, door_height + 0.25, -door_width / 2))
    metal.box((dx - 0.06, 0.45, door_width / 2), (dx + 0.06, door_height + 0.25, door_width / 2 + 0.2))
    metal.box((dx - 0.12, door_height, -door_width / 2 - 0.2), (dx + 0.12, door_height + 0.45, door_width / 2 + 0.2))
    slats = int(door_height / 0.12)
    for k in range(slats):
        y = 0.45 + k * (door_height - 0.45) / slats
        metal.box((dx - 0.03, y, -door_width / 2), (dx + 0.035 * (1 + k % 2), y + 0.1, door_width / 2))
    strip_y = min(height - 1.2, 3.0)
    for zz in (hd + 0.075, -hd - 0.075):
        glass.box((-hw + 1.0, strip_y, zz - 0.02), (hw - 1.0, strip_y + 0.6, zz + 0.02))
        metal.box((-hw + 0.9, strip_y - 0.08, zz - 0.06), (hw - 0.9, strip_y, zz + 0.06))
        metal.box((-hw + 0.9, strip_y + 0.6, zz - 0.06), (hw - 0.9, strip_y + 0.68, zz + 0.06))
        mullions = int((width - 2.0) / 1.5)
        for k in range(mullions + 1):
            x = -hw + 1.0 + k * (width - 2.0) / mullions
            metal.box((x - 0.04, strip_y, zz - 0.05), (x + 0.04, strip_y + 0.6, zz + 0.05))
    rng = Rng(seed)
    if roof == "vault":
        segments = 14
        for k in range(segments):
            a0, a1 = math.pi * k / segments, math.pi * (k + 1) / segments
            for z0 in range(int(-hd), int(hd)):
                z1 = min(z0 + 1, hd)
                p = [(-hw * math.cos(a0), height + 0.2 + hw * 0.55 * math.sin(a0), z0),
                     (-hw * math.cos(a1), height + 0.2 + hw * 0.55 * math.sin(a1), z0),
                     (-hw * math.cos(a1), height + 0.2 + hw * 0.55 * math.sin(a1), z1),
                     (-hw * math.cos(a0), height + 0.2 + hw * 0.55 * math.sin(a0), z1)]
                mid = ((p[0][0] + p[1][0]) / 2, 0.0, 0.0)
                cladding.poly(p, (mid[0], 1.0, 0.0))
        for z in (-hd, hd):
            points = [(-hw * math.cos(math.pi * k / segments), height + 0.2 + hw * 0.55 * math.sin(math.pi * k / segments), z)
                      for k in range(segments + 1)]
            cladding.poly(points, (0.0, 0.0, z))
    else:
        for k in range(2 + int(width * depth / 60)):
            x, z = rng.range(-hw + 1.2, hw - 1.2), rng.range(-hd + 1.2, hd - 1.2)
            metal.box((x - 0.7, height, z - 0.5), (x + 0.7, height + 0.9, z + 0.5), bevel=0.05)
            metal.tube((x, height + 0.9, z), (x, height + 0.95, z), 0.4, sides=12)
        x = rng.range(-hw + 1.0, hw - 1.0)
        metal.box((x - 0.35, height + 0.35, -hd + 0.8), (x + 0.35, height + 0.85, hd - 0.8), bevel=0.03)
        for k in range(3):
            metal.tube((-hw + 0.8 + 0.3 * k, height + 0.35, 0.6), (-hw + 0.8 + 0.3 * k, height + 1.6 + 0.4 * k, 0.6),
                       0.08, sides=8)
        stair(metal, -door_side * (hw + 0.55), height, depth)
    building_details(width, height, depth, door_side, rng, metal, concrete, lit)
    return {"cladding": cladding, "metal": metal, "concrete": concrete, "glass": glass, "lit": lit}


def building_details(width, height, depth, door_side, rng, metal, concrete, lit):
    """What a clad building shows at eye level: a personnel door with its frame, canopy and lamp on the front
    (+z), louvres on the back (-z), and downpipes at the corners."""
    hw, hd = width / 2, depth / 2
    x = -door_side * (hw - 1.6)
    z = hd + 0.09
    concrete.box((x - 0.9, 0.0, z - 0.05), (x + 0.9, 0.6, z + 0.9), bevel=0.04)
    metal.box((x - 0.5, 0.6, z - 0.02), (x + 0.5, 2.75, z + 0.03))
    for sx in (-1, 1):
        metal.box((x + sx * 0.5 - 0.06, 0.6, z - 0.04), (x + sx * 0.5 + 0.06, 2.85, z + 0.08))
    metal.box((x - 0.56, 2.75, z - 0.04), (x + 0.56, 2.85, z + 0.08))
    metal.box((x + 0.3, 1.55, z + 0.03), (x + 0.4, 1.62, z + 0.09))
    metal.box((x - 0.8, 3.0, z - 0.05), (x + 0.8, 3.08, z + 1.0), bevel=0.0)
    lit.box((x - 0.15, 2.92, z + 0.05), (x + 0.15, 3.0, z + 0.25))
    zb = -hd - 0.09
    for xc in (-hw / 2, hw / 2):
        metal.box((xc - 0.7, 1.6, zb - 0.06), (xc + 0.7, 2.6, zb + 0.06))
        for s in range(6):
            y = 1.68 + s * 0.15
            metal.box((xc - 0.62, y, zb - 0.12), (xc + 0.62, y + 0.05, zb))
    for cx in (-1, 1):
        for cz in (-1, 1):
            px, pz = cx * (hw - 0.45), cz * (hd + 0.16)
            metal.tube((px, 0.1, pz), (px, height + 0.1, pz), 0.06, sides=6)
            metal.box((px - 0.12, height - 0.02, pz - 0.1), (px + 0.12, height + 0.25, pz + 0.1))


def stair(metal, x, height, depth):
    """A steel stair along the wall at @p x from the front corner up to a landing at the roof's edge."""
    rise, tread = 0.2, 0.25
    steps = max(2, int(height / rise))
    run = steps * tread
    z0 = depth / 2 - 0.6
    if run + 1.6 > depth:
        return
    for k in range(steps):
        y = (k + 1) * height / steps
        z = z0 - k * tread
        metal.box((x - 0.42, y - 0.04, z - tread), (x + 0.42, y, z))
    for side in (-0.45, 0.45):
        metal.box((x + side - 0.03, 0.0, z0 - 0.05), (x + side + 0.03, 0.1, z0 + 0.05))
        metal.tube((x + side, 0.1, z0), (x + side, height, z0 - run), 0.05, sides=4)
        metal.tube((x + side, 1.0, z0), (x + side, height + 1.0, z0 - run), 0.025, sides=6)
        metal.tube((x + side, 0.1, z0), (x + side, 1.0, z0), 0.025, sides=6)
    landing = z0 - run
    metal.box((x - 0.45, height - 0.06, landing - 1.0), (x + 0.45, height, landing))
    for side in (-0.45, 0.45):
        metal.tube((x + side, height, landing - 1.0), (x + side, height + 1.0, landing - 1.0), 0.025, sides=6)
        metal.tube((x + side, height + 1.0, landing), (x + side, height + 1.0, landing - 1.0), 0.025, sides=6)
    metal.tube((x, 0.0, landing - 0.95), (x, height, landing - 0.95), 0.06, sides=6)


def jersey_barriers(length):
    """Concrete road barriers along x (0.9 m high), each 3 m long with a gap."""
    concrete = Mesh()
    count = max(1, round(length / 3.0))
    step = length / count
    profile = [(-0.3, 0.0), (0.3, 0.0), (0.3, 0.08), (0.16, 0.25), (0.08, 0.9), (-0.08, 0.9), (-0.16, 0.25),
               (-0.3, 0.08)]
    for k in range(count):
        x0, x1 = -length / 2 + k * step + 0.03, -length / 2 + (k + 1) * step - 0.03
        for i in range(len(profile)):
            (z0, y0), (z1, y1) = profile[i], profile[(i + 1) % len(profile)]
            quad = [(x0, y0, z0), (x1, y0, z0), (x1, y1, z1), (x0, y1, z1)]
            concrete.poly(quad, (0.0, -(z1 - z0), (y1 - y0)) if (y1 - y0, z1 - z0) != (0, 0) else (0, -1, 0))
        for x in (x0, x1):
            concrete.poly([(x, y, z) for z, y in profile], (x - (x0 + x1) / 2, 0.0, 0.0))
    return {"concrete": concrete}


def facility_lamp():
    """A steel lamp post with a floodlight head; the light sits at (0, 5, 0)."""
    metal, glass = Mesh(), Mesh()
    metal.tube((0.0, 0.0, 0.0), (0.0, 5.2, 0.0), 0.11, end_radius=0.07, sides=10)
    metal.box((-0.25, 0.0, -0.25), (0.25, 0.4, 0.25), bevel=0.04)
    metal.box((-0.32, 5.05, -0.22), (0.32, 5.3, 0.22), bevel=0.03)
    glass.box((-0.26, 4.99, -0.17), (0.26, 5.05, 0.17))
    return {"metal": metal, "glass": glass}


def wall_lamp():
    """A caged bulkhead light for walls; it faces +z."""
    metal, glass = Mesh(), Mesh()
    metal.box((-0.14, -0.1, 0.0), (0.14, 0.1, 0.06), bevel=0.01)
    glass.box((-0.1, -0.07, 0.06), (0.1, 0.07, 0.14), bevel=0.02)
    for x in (-0.06, 0.06):
        metal.box((x - 0.006, -0.08, 0.06), (x + 0.006, 0.08, 0.16))
    return {"metal": metal, "glass": glass}


def pipe_run(length, count=3, radius=0.16):
    """Parallel pipes along x on brackets every 3 m, their axes at y = 0."""
    metal, paint = Mesh(), Mesh()
    for k in range(count):
        z = (k - (count - 1) / 2) * (2 * radius + 0.12)
        paint.tube((-length / 2, 0.0, z), (length / 2, 0.0, z), radius * (1.0 - 0.2 * (k % 2)), sides=10)
        for x in range(int(-length / 2) + 1, int(length / 2), 3):
            paint.tube((x - 0.04, 0.0, z), (x + 0.04, 0.0, z), radius * 1.15, sides=10)
    span = (count - 1) * (2 * radius + 0.12) / 2 + radius + 0.15
    for x in range(int(-length / 2) + 1, int(length / 2), 3):
        metal.box((x - 0.06, -radius - 0.08, -span), (x + 0.06, -radius - 0.02, span))
    return {"metal": metal, "paint": paint}


def pipe_bridge(length, height):
    """An overhead pipe bridge along x at @p height on two lattice pylons at its ends."""
    parts = pipe_run(length, 3, 0.2)
    for mesh in parts.values():
        for i, p in enumerate(mesh.positions):
            mesh.positions[i] = (p[0], p[1] + height, p[2])
    metal = parts["metal"]
    for x in (-length / 2 + 0.6, length / 2 - 0.6):
        for sz in (-1, 1):
            metal.box((x - 0.5, 0.0, sz * 0.7 - 0.1), (x - 0.3, height - 0.3, sz * 0.7 + 0.1))
            metal.box((x + 0.3, 0.0, sz * 0.7 - 0.1), (x + 0.5, height - 0.3, sz * 0.7 + 0.1))
        metal.box((x - 0.6, height - 0.35, -1.0), (x + 0.6, height - 0.2, 1.0))
        for y in range(1, int(height), 2):
            metal.tube((x - 0.4, y, -0.7), (x + 0.4, y + 1.6, -0.7), 0.03, sides=4, caps=False)
            metal.tube((x - 0.4, y, 0.7), (x + 0.4, y + 1.6, 0.7), 0.03, sides=4, caps=False)
    return parts


def catwalk(length, height):
    """A grated catwalk along x at @p height with railings, on posts, and a stair down at its +x end."""
    metal = Mesh()
    metal.box((-length / 2, height - 0.08, -0.6), (length / 2, height, 0.6))
    for x in range(int(-length / 2), int(length / 2) + 1, 2):
        metal.box((x - 0.06, 0.0, 0.55), (x + 0.06, height, 0.67))
        for z in (-0.6, 0.6):
            metal.box((x - 0.025, height, z - 0.025), (x + 0.025, height + 1.05, z + 0.025))
    for z in (-0.6, 0.6):
        for y in (0.5, 1.05):
            metal.tube((-length / 2, height + y, z), (length / 2, height + y, z), 0.025, sides=6)
    steps = int(height / 0.2)
    for k in range(steps):
        y = height - (k + 1) * 0.2
        x = length / 2 + 0.25 * (k + 1)
        metal.box((x - 0.14, y, -0.5), (x + 0.14, y + 0.05, 0.5))
    metal.tube((length / 2, height + 1.0, 0.6), (length / 2 + 0.25 * steps, 1.0, 0.6), 0.025, sides=6)
    return {"metal": metal}


def container(seed):
    """A 6 m shipping container (2.44 x 2.6 m) with ribbed sides, doors and corner castings."""
    paint, metal = Mesh(), Mesh()
    length, width, height = 6.06, 2.44, 2.59
    paint.box((-length / 2 + 0.08, 0.1, -width / 2 + 0.03), (length / 2 - 0.08, height - 0.1, width / 2 - 0.03))
    for k in range(int(length / 0.28)):
        x = -length / 2 + 0.2 + k * 0.28
        for side in (-1, 1):
            paint.box((x, 0.12, side * width / 2 - 0.05), (x + 0.12, height - 0.12, side * width / 2 + 0.05))
    for sx in (-1, 1):
        for sy in (0, 1):
            metal.box((-length / 2, sy * (height - 0.12), sx * width / 2 - 0.1),
                      (length / 2, sy * (height - 0.12) + 0.12, sx * width / 2 + 0.1))
        for sz in (-1, 1):
            metal.box((sx * length / 2 - 0.12 * (sx > 0), 0.0, sz * width / 2 - 0.12 * (sz > 0)),
                      (sx * length / 2 + 0.12 * (sx < 0), height, sz * width / 2 + 0.12 * (sz < 0)))
    for z in (-0.6, 0.6):
        metal.tube((length / 2 + 0.03, 0.2, z), (length / 2 + 0.03, height - 0.2, z), 0.025, sides=5)
    return {"paint": paint, "metal": metal}


def truck():
    """A boxy utility truck: a cab, a box body, wheels, bumpers and lamps (glass)."""
    paint, metal, glass = Mesh(), Mesh(), Mesh()
    paint.box((-1.0, 0.75, 0.6), (1.0, 2.55, 2.4), bevel=0.12)
    glass.box((-0.92, 1.75, 2.38), (0.92, 2.4, 2.44), bevel=0.02)
    paint.box((-1.15, 0.8, -3.6), (1.15, 3.2, 0.45), bevel=0.06)
    metal.box((-1.05, 0.55, -3.7), (1.05, 0.8, 2.5), bevel=0.04)
    metal.box((-1.1, 0.5, 2.4), (1.1, 0.75, 2.65), bevel=0.05)
    for x in (-0.95, 0.95):
        for z in (1.6, -1.2, -2.6):
            metal.tube((x - 0.15 * (x > 0) + 0.15 * (x < 0), 0.48, z), (x + 0.15 * (x > 0) - 0.15 * (x < 0), 0.48, z),
                       0.46, sides=14)
        glass.box((x - 0.18 if x > 0 else x, 1.0, 2.4), (x if x > 0 else x + 0.18, 1.2, 2.47))
    return {"paint": paint, "metal": metal, "glass": glass}


def chimney(height, radius):
    """A tall stack with bands and a ladder cage, for the facility's skyline."""
    concrete, metal = Mesh(), Mesh()
    concrete.tube((0.0, 0.0, 0.0), (0.0, height, 0.0), radius, end_radius=radius * 0.7, sides=16)
    for k in range(1, 4):
        y = height * k / 4
        r = radius * (1 - 0.3 * k / 4)
        metal.tube((0.0, y - 0.3, 0.0), (0.0, y + 0.3, 0.0), r + 0.05, sides=16, caps=False)
    return {"concrete": concrete, "metal": metal}


def warehouse_silhouette(width, height, depth):
    """A plain distant warehouse block with a sawtooth roof and rows of lit windows, seen only from afar."""
    concrete, glass = Mesh(), Mesh()
    concrete.box((-width / 2, 0.0, -depth / 2), (width / 2, height, depth / 2))
    rng = Rng(int(width * height))
    for z in (-depth / 2 - 0.05, depth / 2 + 0.05):
        for y in (3.0, 7.5):
            for k in range(int(width / 4)):
                if rng.next() < 0.65:
                    x = -width / 2 + 1.0 + k * 4.0
                    glass.box((x, y, z - 0.05), (x + 2.6, y + 1.2, z + 0.05))
    teeth = int(width / 6)
    for k in range(teeth):
        x0 = -width / 2 + k * width / teeth
        x1 = x0 + width / teeth
        quad = [(x0, height, -depth / 2), (x0, height, depth / 2), (x1, height + 2.0, depth / 2), (x1, height + 2.0, -depth / 2)]
        concrete.poly(quad, (-1.0, 1.0, 0.0))
        concrete.poly([(x1, height, -depth / 2), (x1, height + 2.0, -depth / 2), (x1, height + 2.0, depth / 2),
                       (x1, height, depth / 2)], (1.0, 0.0, 0.0))
    return {"concrete": concrete, "lit": glass}


def pad():
    """The extraction pad: a raised concrete slab with a kerb."""
    concrete, metal = Mesh(), Mesh()
    concrete.box((-3.5, -0.05, -3.5), (3.5, 0.04, 3.5), bevel=0.03)
    for k in range(12):
        a = 2 * math.pi * k / 12
        metal.box((3.2 * math.cos(a) - 0.06, 0.04, 3.2 * math.sin(a) - 0.06),
                  (3.2 * math.cos(a) + 0.06, 0.09, 3.2 * math.sin(a) + 0.06), bevel=0.02)
    return {"concrete": concrete, "glass": metal}


# --- The kit ------------------------------------------------------------------------------------------------

def outpost_pieces():
    side = (layout.OUTPOST_HALF_WIDTH - layout.GATE_HALF_WIDTH)
    depth = layout.OUTPOST_FRONT - layout.OUTPOST_BACK
    pieces = {
        "palisade_front": palisade(side, layout.WALL_HEIGHT, 3),
        "palisade_side": palisade(depth, layout.WALL_HEIGHT, 5),
        "palisade_back": palisade(2 * layout.OUTPOST_HALF_WIDTH, layout.WALL_HEIGHT, 9),
        "gate": gate(),
        "radio_mast": radio_mast(10.0),
        "sandbags": sandbags(3.6),
        "barrel": barrel(),
        "fence": fence(12.0),
        "lamp_post": lamp_post(),
        "fire_pit": fire_pit(),
        "log_pile": log_pile(),
    }
    for seed in range(3):
        pieces[f"grass_{seed}"] = grass_patch(seed + 41)
    for name, _, half in layout.OUTPOST_BUILDINGS:
        if name == "Watchtower":
            pieces["watchtower"] = watchtower(half)
        else:
            pieces[name.lower()] = cabin(2 * half[0], 2 * half[1], 2 * half[2], 1.1)
    for index, (_, half) in enumerate(layout.OUTPOST_CRATES):
        pieces[f"crate_outpost_{index}"] = crate(half, index)
    for seed in range(3):
        pieces[f"pine_{seed}"] = pine(seed + 1)
    pieces["terrain_outpost"] = OUTPOST_TERRAIN.meshes(outpost_ground)
    return pieces


def facility_pieces():
    side = layout.FACILITY_HALF_WIDTH - layout.FACILITY_GATE_HALF_WIDTH
    depth = layout.FACILITY_FRONT - layout.FACILITY_BACK
    wall = layout.FACILITY_HALF_WIDTH - layout.COURTYARD_GAP
    pieces = {
        "wall_front": concrete_wall(side, layout.FENCE_HEIGHT),
        "wall_side": concrete_wall(depth, layout.FENCE_HEIGHT),
        "wall_back": concrete_wall(2 * layout.FACILITY_HALF_WIDTH, layout.FENCE_HEIGHT),
        "barriers": jersey_barriers(wall),
        "facility_lamp": facility_lamp(),
        "wall_lamp": wall_lamp(),
        "pipe_run": pipe_run(9.0),
        "pipe_bridge": pipe_bridge(24.0, 5.6),
        "catwalk": catwalk(8.0, 3.2),
        "container": container(1),
        "truck": truck(),
        "chimney": chimney(38.0, 2.2),
        "warehouse": warehouse_silhouette(36.0, 12.0, 20.0),
        "pad": pad(),
        "barrel_facility": barrel(),
    }
    doors = {"Laboratory": 1, "Generator": -1, "Hangar": 1, "Control Room": -1}
    for index, (name, _, half) in enumerate(layout.FACILITY_BUILDINGS):
        key = name.lower().replace(" ", "_")
        pieces[key] = industrial(2 * half[0], 2 * half[1], 2 * half[2], doors[name],
                                 roof="vault" if name == "Hangar" else "flat", seed=index + 3)
    for index, (_, half) in enumerate(layout.FACILITY_CRATES):
        pieces[f"crate_facility_{index}"] = crate(half, index + 10)
    pieces["terrain_facility"] = FACILITY_TERRAIN.meshes(facility_ground)
    return pieces


def quantize(value):
    """value to four decimals; -0.0 becomes 0.0, so every platform writes the same bytes."""
    return round(value, 4) + 0.0


def write_kit(path):
    """kit.gltf and kit.bin: one node and mesh per piece and slot, named "<piece>.<slot>"."""
    gltf = Gltf()
    nodes, meshes = [], []
    pieces = dict(outpost_pieces(), **facility_pieces())
    for piece in sorted(pieces):
        for slot in sorted(pieces[piece]):
            mesh = pieces[piece][slot]
            if not mesh.indices:
                continue
            if len(mesh.positions) > 65535:
                raise ValueError(f"{piece}.{slot}: {len(mesh.positions)} vertices, more than 16-bit indices hold")
            rounded = [tuple(quantize(c) for c in p) for p in mesh.positions]
            attributes = {"POSITION": gltf.accessor("3f", rounded, 5126, "VEC3", minmax=True),
                          "NORMAL": gltf.accessor("3f", [tuple(quantize(c) for c in n) for n in mesh.normals],
                                                  5126, "VEC3"),
                          "TANGENT": gltf.accessor("4f", [tuple(quantize(c) for c in t) for t in mesh.tangents()],
                                                   5126, "VEC4"),
                          "TEXCOORD_0": gltf.accessor("2f", [tuple(quantize(c) for c in uv) for uv in mesh.uvs],
                                                      5126, "VEC2")}
            indices = gltf.accessor("H", mesh.indices, 5123, "SCALAR")
            meshes.append({"name": f"{piece}.{slot}", "primitives": [{"attributes": attributes, "indices": indices}]})
            nodes.append({"name": f"{piece}.{slot}", "mesh": len(meshes) - 1})
    bin_path = path.with_suffix(".bin")
    document = {"asset": {"version": "2.0", "generator": "illusion shooter make_kit.py"}, "scene": 0,
                "scenes": [{"nodes": list(range(len(nodes)))}], "nodes": nodes, "meshes": meshes,
                "buffers": [{"byteLength": len(gltf.blob), "uri": bin_path.name}], "bufferViews": gltf.views,
                "accessors": gltf.accessors}
    path.parent.mkdir(parents=True, exist_ok=True)
    bin_path.write_bytes(bytes(gltf.blob))
    path.write_text(json.dumps(document, separators=(",", ":")) + "\n", encoding="utf-8", newline="\n")
    return sorted(node["name"] for node in nodes)


# --- Signs --------------------------------------------------------------------------------------------------

FONT = {  # 5 x 7 glyphs, one string of five bits per row
    "A": "01110 10001 10001 11111 10001 10001 10001", "B": "11110 10001 10001 11110 10001 10001 11110",
    "C": "01111 10000 10000 10000 10000 10000 01111", "D": "11110 10001 10001 10001 10001 10001 11110",
    "E": "11111 10000 10000 11110 10000 10000 11111", "G": "01111 10000 10000 10111 10001 10001 01111",
    "H": "10001 10001 10001 11111 10001 10001 10001", "I": "11111 00100 00100 00100 00100 00100 11111",
    "L": "10000 10000 10000 10000 10000 10000 11111", "N": "10001 11001 10101 10011 10001 10001 10001",
    "O": "01110 10001 10001 10001 10001 10001 01110", "R": "11110 10001 10001 11110 10100 10010 10001",
    "S": "01111 10000 10000 01110 00001 00001 11110", "T": "11111 00100 00100 00100 00100 00100 00100",
    "V": "10001 10001 10001 10001 10001 01010 00100", "Y": "10001 10001 01010 00100 00100 00100 00100",
    "0": "01110 10011 10101 10101 10101 11001 01110", "4": "00010 00110 01010 10010 11111 00010 00010",
    "7": "11111 00001 00010 00100 01000 01000 01000", " ": "00000 00000 00000 00000 00000 00000 00000",
    "-": "00000 00000 00000 11111 00000 00000 00000",
}


def text_mask(text, x, y, scale):
    """A function (px, py) -> 1 inside the glyphs of @p text drawn at (x, y) with @p scale pixels per dot."""
    rows = {}
    for k, char in enumerate(text):
        for r, bits in enumerate(FONT[char].split()):
            for c, bit in enumerate(bits):
                if bit == "1":
                    rows[(k * 6 + c, r)] = True

    def inside(px, py):
        return rows.get((int((px - x) // scale), int((py - y) // scale)), False) if px >= x and py >= y else False

    return inside


def sign_cell(index, px, py):
    """The RGBA of pixel (px, py) of the sign of atlas cell @p index."""
    w, h = SIGN_CELL
    border = px < 4 or py < 4 or px >= w - 4 or py >= h - 4
    if index == 0:  # SECTOR 7: white on blue
        label = text_mask("SECTOR 7", 16, 24, 2)
        return (0.95, 0.95, 0.95, 1.0) if border or label(px, py) else (0.05, 0.18, 0.45, 1.0)
    if index == 1:  # DANGER: black on yellow
        label = text_mask("DANGER", 28, 22, 2.5)
        return (0.05, 0.05, 0.05, 1.0) if border or label(px, py) else (0.95, 0.75, 0.05, 1.0)
    if index == 2:  # HIGH VOLTAGE: yellow with a black bolt
        label = text_mask("HIGH VOLTAGE", 28, 40, 1.4)
        bolt = abs((px - 14) - 0.5 * (py - 32) * (1 if py < 32 else -1)) < 3 and 12 < py < 52
        dark = border or label(px, py) or bolt
        return (0.05, 0.05, 0.05, 1.0) if dark else (0.95, 0.78, 0.08, 1.0)
    if index == 3:  # HANGAR B: white on dark grey
        label = text_mask("HANGAR B", 16, 24, 2)
        return (0.92, 0.92, 0.9, 1.0) if label(px, py) else (0.12, 0.13, 0.14, 1.0)
    if index == 4:  # NO ENTRY: white on red
        label = text_mask("NO ENTRY", 16, 24, 2)
        return (0.97, 0.97, 0.97, 1.0) if border or label(px, py) else (0.72, 0.06, 0.05, 1.0)
    if index == 5:  # hazard stripes
        stripe = int((px + py) / 12) % 2 == 0
        return (0.95, 0.72, 0.05, 1.0) if stripe else (0.06, 0.06, 0.06, 1.0)
    if index == 6:  # floor arrow, painted
        cx, cy = px - w / 2, py - h / 2
        shaft = abs(cy) < 6 and -40 < cx < 10
        head = cx >= 10 and abs(cy) < (34 - cx) * 0.9
        return (0.92, 0.9, 0.82, 0.85) if shaft or head else (0.0, 0.0, 0.0, 0.0)
    cx, cy = px - w / 2, py - h / 2  # 7: the extraction pad's H in a ring
    ring = 26 < math.hypot(cx, cy * 2.0) < 31
    letter = text_mask("H", w / 2 - 10, h / 2 - 14, 4)(px, py)
    return (0.95, 0.92, 0.85, 0.9) if ring or letter else (0.0, 0.0, 0.0, 0.0)


def write_signs(path):
    """signs.png: SIGN_COLUMNS x SIGN_ROWS cells of SIGN_CELL pixels, RGBA."""
    w, h = SIGN_CELL
    width, height = w * SIGN_COLUMNS, h * SIGN_ROWS
    rows = []
    for y in range(height):
        row = bytearray(b"\x00")
        for x in range(width):
            cell = (y // h) * SIGN_COLUMNS + x // w
            row += bytes(int(255 * min(max(c, 0.0), 1.0)) for c in sign_cell(cell, x % w, y % h))
        rows.append(bytes(row))

    def chunk(kind, data):
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)

    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(b"".join(rows), 9)) + chunk(b"IEND", b""))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png)


def write_sign_material(path):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps({"format": "illusion.material", "version": 2, "shader": "builtin:/shader/decal",
                                "material": {"name": "Signs"},
                                "parameters": {"baseColorTexture": SIGNS, "baseColorFactor": [1.0, 1.0, 1.0, 1.0],
                                               "roughnessFactor": 0.55, "atlasColumns": SIGN_COLUMNS,
                                               "atlasRows": SIGN_ROWS}}, indent=2) + "\n",
                    encoding="utf-8", newline="\n")


def write_marks_material(path):
    """ground_marks.material: the decal material of assets/shaders/ground.shader (puddles, stains, paint, dirt,
    leaves and grime; Decal::variant picks the mark)."""
    path.write_text(json.dumps({"format": "illusion.material", "version": 2, "shader": MARKS_SHADER,
                                "material": {"name": "Ground Marks"}, "parameters": {"strength": 1.0}},
                               indent=2) + "\n", encoding="utf-8", newline="\n")


def main():
    names = write_kit(ROOT / "models" / "kit.gltf")
    write_signs(ROOT / "textures" / "signs.png")
    write_sign_material(ROOT / "materials" / "signs.material")
    write_marks_material(ROOT / "materials" / "ground_marks.material")
    print(f"kit.gltf: {len(names)} pieces")


if __name__ == "__main__":
    main()
