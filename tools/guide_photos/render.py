"""Render the pictures of the photo guide with Blender (pip install bpy).

Usage: render.py <dice|metal|blank> <pixels> <samples> <out.png>
Run from an empty directory, after pack.py --grid for the metal plate, and turn
the results into main/ui/assets/guide_*.z with pack.py. The words on the plates
are a published BIP39 test vector.
"""

import json
import math
import random
import sys
from pathlib import Path

import bpy
from mathutils import Matrix, Vector
from bpy_extras.object_utils import world_to_camera_view

kind, res, spp, out = (
    sys.argv[1],
    int(sys.argv[2]),
    int(sys.argv[3]),
    sys.argv[4],
)
bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene
sc.render.engine = "CYCLES"
sc.cycles.samples = spp
sc.cycles.use_denoising = True
sc.cycles.device = "CPU"
sc.render.resolution_x = sc.render.resolution_y = res
sc.view_settings.view_transform = "AgX"
sc.view_settings.look = "AgX - Medium High Contrast"
col = bpy.context.collection


def mat(n):
    m = bpy.data.materials.new(n)
    m.use_nodes = True
    return m, m.node_tree.nodes, m.node_tree.links


def wood():
    m, N, L = mat("wood")
    b = N["Principled BSDF"]
    tc = N.new("ShaderNodeTexCoord")
    mp = N.new("ShaderNodeMapping")
    mp.inputs["Scale"].default_value = (
        (0.9, 0.05, 0.5) if kind != "dice" else (0.4, 0.022, 0.3)
    )
    n = N.new("ShaderNodeTexNoise")
    n.inputs["Scale"].default_value = 3
    n.inputs["Detail"].default_value = 9
    n.inputs["Distortion"].default_value = 1.2
    r = N.new("ShaderNodeValToRGB")
    r.color_ramp.elements[0].color = (0.045, 0.02, 0.01, 1)
    r.color_ramp.elements[1].color = (0.13, 0.06, 0.028, 1)
    r.color_ramp.elements[0].position = 0.3
    r.color_ramp.elements[1].position = 0.72
    L.new(tc.outputs["Object"], mp.inputs[0])
    L.new(mp.outputs[0], n.inputs["Vector"])
    L.new(n.outputs[0], r.inputs[0])
    L.new(r.outputs[0], b.inputs["Base Color"])
    bp = N.new("ShaderNodeBump")
    bp.inputs["Strength"].default_value = 0.12
    L.new(n.outputs[0], bp.inputs["Height"])
    L.new(bp.outputs[0], b.inputs["Normal"])
    b.inputs["Roughness"].default_value = 0.42
    return m


def steel(img=None):
    m, N, L = mat("steel")
    b = N["Principled BSDF"]
    b.inputs["Metallic"].default_value = 1
    b.inputs["Base Color"].default_value = (0.62, 0.62, 0.63, 1)
    tc = N.new("ShaderNodeTexCoord")
    mp = N.new("ShaderNodeMapping")
    mp.inputs["Scale"].default_value = (0.12, 14, 1)
    n = N.new("ShaderNodeTexNoise")
    n.inputs["Scale"].default_value = 1.3
    n.inputs["Detail"].default_value = 5
    L.new(tc.outputs["Object"], mp.inputs[0])
    L.new(mp.outputs[0], n.inputs["Vector"])
    r = N.new("ShaderNodeMapRange")
    r.inputs["To Min"].default_value = 0.34
    r.inputs["To Max"].default_value = 0.5
    L.new(n.outputs[0], r.inputs[0])
    L.new(r.outputs[0], b.inputs["Roughness"])
    bp = N.new("ShaderNodeBump")
    bp.inputs["Strength"].default_value = 0.05
    L.new(n.outputs[0], bp.inputs["Height"])
    L.new(bp.outputs[0], b.inputs["Normal"])
    if img:
        t = N.new("ShaderNodeTexImage")
        t.image = bpy.data.images.load(str(Path(img).resolve()))
        mm = N.new("ShaderNodeMapping")
        W = json.load(open(img + ".json"))
        mm.inputs["Scale"].default_value = (1 / W[0], 1 / W[1], 1)
        mm.inputs["Location"].default_value = (0.5, 0.5, 0)
        L.new(tc.outputs["Object"], mm.inputs[0])
        L.new(mm.outputs[0], t.inputs[0])
        x = N.new("ShaderNodeMix")
        x.data_type = "RGBA"
        x.inputs[6].default_value = (0.05, 0.05, 0.055, 1)
        x.inputs[7].default_value = (0.62, 0.62, 0.63, 1)
        L.new(t.outputs[0], x.inputs[0])
        L.new(x.outputs[2], b.inputs["Base Color"])
        L.new(t.outputs[0], b.inputs["Metallic"])
    return m


def plain(n, c, r):
    m, N, L = mat(n)
    b = N["Principled BSDF"]
    b.inputs["Base Color"].default_value = (*c, 1)
    b.inputs["Roughness"].default_value = r
    return m


def apply(o):
    dg = bpy.context.evaluated_depsgraph_get()
    me = bpy.data.meshes.new_from_object(o.evaluated_get(dg))
    o.modifiers.clear()
    o.data = me


def cube(sx, sy, sz, bev, seg=4):
    bpy.ops.mesh.primitive_cube_add(size=1)
    o = bpy.context.object
    o.scale = (sx, sy, sz)
    bpy.ops.object.transform_apply(scale=True)
    md = o.modifiers.new("b", "BEVEL")
    md.width = bev
    md.segments = seg
    apply(o)
    return o


def cut(o, parts, m):
    bpy.ops.object.select_all(action="DESELECT")
    for p in parts:
        p.select_set(True)
        p.data.materials.append(m)
    bpy.context.view_layer.objects.active = parts[0]
    bpy.ops.object.join()
    c = bpy.context.object
    md = o.modifiers.new("c", "BOOLEAN")
    md.object = c
    md.operation = "DIFFERENCE"
    md.solver = "EXACT"
    md.material_mode = "TRANSFER"
    md.use_self = False
    apply(o)
    bpy.data.objects.remove(c)


def area(loc, size, power, rot=None, c=(1, 1, 1)):
    l = bpy.data.lights.new("a", "AREA")
    l.size = size
    l.energy = power
    l.color = c
    o = bpy.data.objects.new("a", l)
    o.location = loc
    o.rotation_euler = (
        (Vector((0, 0, 0)) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
    )
    col.objects.link(o)


def camera(dist, tilt, fov, az=0, target=(0, 0, 0)):
    c = bpy.data.cameras.new("c")
    c.angle = math.radians(fov)
    o = bpy.data.objects.new("c", c)
    t = math.radians(tilt)
    a = math.radians(az)
    o.location = (
        Vector(target)
        + Vector(
            (math.sin(t) * math.sin(a), -math.sin(t) * math.cos(a), math.cos(t))
        )
        * dist
    )
    o.rotation_euler = (
        (Vector(target) - o.location).to_track_quat("-Z", "Y").to_euler()
    )
    col.objects.link(o)
    sc.camera = o
    return o


w = bpy.data.worlds.new("w")
sc.world = w
w.use_nodes = True
w.node_tree.nodes["Background"].inputs[0].default_value = (0.8, 0.85, 0.95, 1)
w.node_tree.nodes["Background"].inputs[1].default_value = 0.35
bpy.ops.mesh.primitive_plane_add(size=900)
bpy.context.object.data.materials.append(wood())
W = (
    (
        Path(__file__).parents[2]
        / "components/libwally-core/upstream/src/data/wordlists/english.txt"
    )
    .read_text()
    .split()
)
nums = [
    W.index(x) + 1
    for x in "scheme spot photo card baby mountain device kick cradle pact join borrow".split()
]
marks = [
    (r, c) for r, n in enumerate(nums) for c in range(12) if n >> (11 - c) & 1
]
if kind == "dice":
    D = 16
    die = cube(D, D, D, 2.2, 5)
    die.data.materials.append(plain("ivory", (0.86, 0.85, 0.82), 0.25))
    bpy.ops.object.shade_smooth()
    P = {
        1: [(0, 0)],
        2: [(-1, -1), (1, 1)],
        3: [(-1, -1), (0, 0), (1, 1)],
        4: [(-1, -1), (1, 1), (-1, 1), (1, -1)],
        5: [(-1, -1), (1, 1), (-1, 1), (1, -1), (0, 0)],
        6: [(-1, -1), (1, 1), (-1, 1), (1, -1), (-1, 0), (1, 0)],
    }
    F = {
        1: Matrix.Identity(3),
        6: Matrix.Rotation(math.pi, 3, "X"),
        2: Matrix.Rotation(math.pi / 2, 3, "X"),
        5: Matrix.Rotation(-math.pi / 2, 3, "X"),
        3: Matrix.Rotation(math.pi / 2, 3, "Y"),
        4: Matrix.Rotation(-math.pi / 2, 3, "Y"),
    }
    sp = []
    for f, m in F.items():
        for x, y in P[f]:
            r = 2.7 if f == 1 else 2.1
            bpy.ops.mesh.primitive_uv_sphere_add(
                radius=r,
                segments=24,
                ring_count=14,
                location=m @ Vector((x * 4, y * 4, D / 2 + r * 0.35)),
            )
            sp.append(bpy.context.object)
    cut(die, sp, plain("pip", (0.01, 0.01, 0.012), 0.4))
    rng = random.Random(5)
    pts = []
    while len(pts) < 50:
        x, y = rng.uniform(-78, 78), rng.uniform(-78, 78)
        if x * x + y * y < 92**2 and all(
            (x - a) ** 2 + (y - b) ** 2 > (19.5) ** 2 for a, b in pts
        ):
            pts.append((x, y))
        elif rng.random() < 1e-5:
            pts = []
    for i, (x, y) in enumerate(pts):
        o = die if i == 0 else bpy.data.objects.new("d", die.data)
        if i:
            col.objects.link(o)
        f = rng.choice(list(F))
        o.location = (x, y, D / 2)
        o.rotation_euler = (
            Matrix.Rotation(rng.uniform(0, 6.3), 3, "Z") @ F[f].transposed()
        ).to_euler()
    cam = camera(520, 18, 22, 8)
    area((-250, 200, 420), 260, 5.5e6)
    area((300, -150, 350), 200, 1.6e6, c=(1, 0.93, 0.85))
else:
    blank = kind == "blank"
    if blank:
        o = cube(50, 50, 2, 0.5)
        o.data.materials.append(steel())
        X = lambda c: -21 + 3.5 * c
        Y = lambda r: 21 - 3.5 * r
        pts = (
            [(i, 0) for i in range(13)]
            + [(0, i) for i in range(1, 13)]
            + [(c + 1, r + 1) for r, c in marks]
        )
        rng = random.Random(2)
        parts = []
        for c, r in pts:
            bpy.ops.mesh.primitive_cylinder_add(
                radius=0.68,
                depth=9,
                vertices=28,
                location=(
                    X(c) + rng.gauss(0, 0.08),
                    Y(r) + rng.gauss(0, 0.08),
                    0,
                ),
            )
            parts.append(bpy.context.object)
        size = 50
    else:
        PW, PH = 62, 62
        o = cube(PW, PH, 2, 0.5)
        o.data.materials.append(steel("grid.png"))
        G = 4.3
        x0, y0 = -PW / 2 + 8.2, PH / 2 - 7.6
        parts = []
        rng = random.Random(3)
        for r, c in marks:
            R = 1.75
            bpy.ops.mesh.primitive_uv_sphere_add(
                radius=R,
                segments=28,
                ring_count=16,
                location=(
                    x0 + G * (c + 0.5) + rng.gauss(0, 0.1),
                    y0 - G * (r + 0.5) + rng.gauss(0, 0.1),
                    1 + R * 0.62,
                ),
            )
            parts.append(bpy.context.object)
        size = 62
    cut(
        o,
        parts,
        (
            plain("dent", (0.03, 0.03, 0.035), 0.5)
            if not blank
            else plain("edge", (0.12, 0.12, 0.125), 0.4)
        ),
    )
    o.location = (0, 0, 1)
    o.rotation_euler = (0, 0, math.radians(-3))
    cam = camera(size * 3.15, 18, 22, 1)
    k = size / 50
    area((-90 * k, 130 * k, 150 * k), 150 * k, 5.5e5 * k * k)
    area((130 * k, -40 * k, 120 * k), 70 * k, 1.0e5 * k * k, c=(1, 0.93, 0.85))
    bpy.context.view_layer.update()
    if blank:
        P = [
            (-23, 23),
            (23, 23),
            (23, 19.2),
            (-19.2, 19.2),
            (-19.2, -23),
            (-23, -23),
        ]
        json.dump(
            [
                [
                    (
                        v := world_to_camera_view(
                            sc, cam, o.matrix_world @ Vector((x, y, 1))
                        )
                    ).x,
                    1 - v.y,
                ]
                for x, y in P
            ],
            open("L.json", "w"),
        )
sc.render.filepath = str(Path(out).resolve())
bpy.ops.render.render(write_still=True)
