"""render_plates.py - Curvez's panel in Blender (Cycles), from the print in build/chassis/ (panel_paint.py) into tools/plates/.
The family's panel bake (Strataz / PanelStudies kit): same light, knobs and materials.

    blender -b -P tools/render_plates.py -- [--draft] [--cpu] [--page volume]
Pages with keys are baked twice: at rest and with every key lit; make_skin.py cuts the key pictures from the two."""
import json
import math
import sys
from pathlib import Path
from types import SimpleNamespace

import bmesh
import bpy
from mathutils import Vector

HERE = Path(__file__).resolve().parent
CHASSIS = HERE.parent / "build" / "chassis"
OUT = HERE / "plates"
OUT.mkdir(exist_ok=True)

G = SimpleNamespace(W=1280, H=628, PPU=100.0, TILT=15.0, PANEL_Z=0.42, CHEEK=34, KNOB=(0.28, 0.31), CAP=0.56, HEADER_Y=32)
G.PAGES = [SimpleNamespace(id=p["id"], cells=[SimpleNamespace(**c) for c in p["cells"]], glasses=p["glasses"], keys=p["keys"])
           for p in json.loads((CHASSIS / "spec.json").read_text(encoding="utf8"))]

ARGS = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
DRAFT = "--draft" in ARGS
WANT = [b for a, b in zip(ARGS, ARGS[1:]) if a == "--page"]
PAGES_TO_RENDER = [p for p in G.PAGES if not WANT or p.id in WANT]
M = dict(panel=(68, 74, 84), knob=(30, 30, 34), cap=(40, 40, 46), collar=(188, 190, 196), rim=(34, 36, 42), glass=(0.005, 0.006, 0.008),
         wood=((30, 18, 11), (62, 38, 22), (104, 68, 40)))
T = math.radians(G.TILT)
ST, CT = math.sin(T), math.cos(T)
Z = G.PANEL_Z


def wx(px):
    return (px - G.W / 2.0) / G.PPU


def wy(py, z):
    return ((G.H / 2.0 - py) / G.PPU - z * ST) / CT


def srgb(c):
    return tuple(((v / 255.0) / 12.92) if v / 255.0 <= 0.04045 else (((v / 255.0) + 0.055) / 1.055) ** 2.4 for v in c)


def setup_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 32 if DRAFT else 192
    scene.cycles.use_denoising = True
    prefs = bpy.context.preferences.addons["cycles"].preferences
    for backend in (() if "--cpu" in ARGS else ("OPTIX", "CUDA", "HIP", "METAL")):
        try:
            prefs.compute_device_type = backend
            prefs.refresh_devices()
            if any(dev.type == backend for dev in prefs.devices):
                for dev in prefs.devices:
                    dev.use = dev.type == backend
                scene.cycles.device = "GPU"
                break
        except (TypeError, RuntimeError):
            continue
    scene.render.resolution_x, scene.render.resolution_y = G.W, G.H
    scene.render.resolution_percentage = 100
    scene.render.image_settings.color_mode = "RGB"
    scene.world = bpy.data.worlds.new("Warm studio")
    scene.world.use_nodes = True
    scene.world.node_tree.nodes["Background"].inputs[0].default_value = (0.18, 0.17, 0.19, 1)
    scene.world.node_tree.nodes["Background"].inputs[1].default_value = 0.55
    scene.view_settings.view_transform = "Standard"
    scene.view_settings.look = "None"
    scene.view_settings.exposure = 0.42
    return scene


def material(name, color, metal=0.0, rough=0.4, coat=0.0, spec=None):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    p = m.node_tree.nodes["Principled BSDF"]
    p.inputs["Base Color"].default_value = (*color, 1)
    p.inputs["Metallic"].default_value = metal
    p.inputs["Roughness"].default_value = rough
    if coat:
        p.inputs["Coat Weight"].default_value = coat
        p.inputs["Coat Roughness"].default_value = 0.10
    if spec is not None:
        p.inputs["Specular IOR Level"].default_value = spec
    return m


def grain(m, scale, strength):
    nt = m.node_tree
    noise = nt.nodes.new("ShaderNodeTexNoise")
    noise.inputs["Scale"].default_value = scale
    bump = nt.nodes.new("ShaderNodeBump")
    bump.inputs["Strength"].default_value = strength
    bump.inputs["Distance"].default_value = 0.01
    nt.links.new(noise.outputs["Fac"], bump.inputs["Height"])
    nt.links.new(bump.outputs["Normal"], nt.nodes["Principled BSDF"].inputs["Normal"])
    return m


def projected(m, picture, x0, y0, w, h, z, top_only=None, emit=0.0):
    nt = m.node_tree
    bsdf = nt.nodes["Principled BSDF"]
    geo = nt.nodes.new("ShaderNodeNewGeometry")
    mp = nt.nodes.new("ShaderNodeMapping")
    mp.inputs["Scale"].default_value = (G.PPU / w, G.PPU * CT / h, 1)
    mp.inputs["Location"].default_value = ((G.W / 2.0 - x0) / w, 1.0 - (G.H / 2.0 - y0) / h + z * ST * G.PPU / h, 0)
    tex = nt.nodes.new("ShaderNodeTexImage")
    tex.image = bpy.data.images.load(str(CHASSIS / picture))
    tex.extension = "EXTEND"
    tex.interpolation = "Cubic"
    nt.links.new(geo.outputs["Position"], mp.inputs["Vector"])
    nt.links.new(mp.outputs["Vector"], tex.inputs["Vector"])
    out = tex.outputs["Color"]
    if top_only is not None:
        sep = nt.nodes.new("ShaderNodeSeparateXYZ")
        top = nt.nodes.new("ShaderNodeMapRange")
        top.inputs["From Min"].default_value, top.inputs["From Max"].default_value = 0.55, 0.90
        mix = nt.nodes.new("ShaderNodeMix")
        mix.data_type = "RGBA"
        mix.inputs["A"].default_value = (*top_only, 1)
        nt.links.new(geo.outputs["Normal"], sep.inputs["Vector"])
        nt.links.new(sep.outputs["Z"], top.inputs["Value"])
        nt.links.new(top.outputs["Result"], mix.inputs["Factor"])
        nt.links.new(out, mix.inputs["B"])
        out = mix.outputs["Result"]
    nt.links.new(out, bsdf.inputs["Base Color"])
    if emit:
        nt.links.new(out, bsdf.inputs["Emission Color"])
        bsdf.inputs["Emission Strength"].default_value = emit
    return m


# Reuse Mothz's walnut grain and finish on both sides of the panel.
def walnut():
    """Matte oiled dark walnut cheeks (no clear coat, so no harsh glare)."""
    m = material("Walnut", (0.10, 0.06, 0.035), 0.0, 0.70, 0.0, 0.08)
    nt = m.node_tree
    bsdf = nt.nodes["Principled BSDF"]
    geo = nt.nodes.new("ShaderNodeNewGeometry")
    mp = nt.nodes.new("ShaderNodeMapping")
    mp.inputs["Scale"].default_value = (5.2, 0.30, 5.0)
    wave = nt.nodes.new("ShaderNodeTexWave")
    wave.wave_type = "BANDS"
    wave.bands_direction = "X"
    wave.inputs["Scale"].default_value = 1.7
    wave.inputs["Distortion"].default_value = 5.5
    wave.inputs["Detail"].default_value = 4.5
    wave.inputs["Detail Scale"].default_value = 1.4
    fine = nt.nodes.new("ShaderNodeTexNoise")
    fine.inputs["Scale"].default_value = 28.0
    fine.inputs["Detail"].default_value = 6.0
    add = nt.nodes.new("ShaderNodeMath")
    add.operation = "MULTIPLY_ADD"
    add.inputs[1].default_value = 0.35
    ramp = nt.nodes.new("ShaderNodeValToRGB")
    e = ramp.color_ramp.elements
    e[0].position, e[0].color = 0.16, (*srgb(M["wood"][0]), 1)
    e[1].position, e[1].color = 0.94, (*srgb(M["wood"][2]), 1)
    mid = ramp.color_ramp.elements.new(0.54)
    mid.color = (*srgb(M["wood"][1]), 1)
    bump = nt.nodes.new("ShaderNodeBump")
    bump.inputs["Strength"].default_value = 0.06
    bump.inputs["Distance"].default_value = 0.01
    nt.links.new(geo.outputs["Position"], mp.inputs["Vector"])
    nt.links.new(mp.outputs["Vector"], wave.inputs["Vector"])
    nt.links.new(mp.outputs["Vector"], fine.inputs["Vector"])
    nt.links.new(fine.outputs["Fac"], add.inputs[0])
    nt.links.new(wave.outputs["Fac"], add.inputs[2])
    nt.links.new(add.outputs["Value"], ramp.inputs["Fac"])
    nt.links.new(ramp.outputs["Color"], bsdf.inputs["Base Color"])
    nt.links.new(fine.outputs["Fac"], bump.inputs["Height"])
    nt.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])
    return m


def finish(o, name, mat, bevel=0.0, segments=4):
    o.name = name
    o.data.materials.append(mat)
    if bevel:
        mod = o.modifiers.new("Rolled edge", "BEVEL")
        mod.width, mod.segments = bevel, segments
        normal = o.modifiers.new("Machined normals", "WEIGHTED_NORMAL")
        normal.keep_sharp = True
    return o


def box(name, loc, dims, mat, bevel=0.03, segments=4):
    bpy.ops.mesh.primitive_cube_add(size=1, location=loc)
    o = bpy.context.object
    o.dimensions = dims
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    return finish(o, name, mat, bevel, segments)


def slab(name, x0, y0, x1, y1, z1, h, mat, bevel=0.03, segments=4):
    ya, yb = wy(y0, z1), wy(y1, z1)
    return box(name, (wx((x0 + x1) / 2.0), (ya + yb) / 2.0, z1 - h / 2.0),
               ((x1 - x0) / G.PPU, ya - yb, h), mat, bevel, segments)


def lathe(scene, name, x, y, z0, profile, mat, flutes=0, depth=0.0, seg=200):
    bm = bmesh.new()
    loops = []
    for zf, rf, kw in profile:
        loop = []
        for i in range(seg):
            a = i * math.tau / seg
            g = (0.5 - 0.5 * math.cos(flutes * a)) ** 1.6 if flutes else 0.0
            r = rf * (1.0 - depth * kw * g)
            loop.append(bm.verts.new((r * math.cos(a), r * math.sin(a), zf)))
        loops.append(loop)
    for la, lb in zip(loops, loops[1:]):
        for i in range(seg):
            j = (i + 1) % seg
            bm.faces.new((la[i], la[j], lb[j], lb[i]))
    bm.faces.new(loops[-1])
    bm.faces.new(list(reversed(loops[0])))
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    for f in me.polygons:
        f.use_smooth = len(f.vertices) == 4
    o = bpy.data.objects.new(name, me)
    o.location = (x, y, z0)
    scene.collection.objects.link(o)
    me.materials.append(mat)
    return o


def render_page(page, lit=False):
    page_name = page.id.replace(" ", "")
    scene = setup_scene()
    PANEL = srgb(M["panel"])
    black = material("Knob body", srgb(M["knob"]), 0.0, 0.40, 0.18)
    captop = material("Knob cap", srgb(M["cap"]), 0.0, 0.50, 0.0, 0.30)
    collar = material("Collar", srgb(M["collar"]), 1.0, 0.36)
    bezel = material("Bezel", srgb(M["rim"]), 0.0, 0.42, 0.15)
    rim = material("Window rim", srgb(M["rim"]), 0.0, 0.34, 0.25)
    slot = material("Slot", (0.002, 0.002, 0.003), 0.0, 0.8)
    glass = material("Readout glass", M.get("glass", (0.007, 0.006, 0.005)), 0.0, 0.45, 0.0, 0.10)
    lens = material("Big glass", M.get("glass", (0.004, 0.004, 0.004)), 0.0, 0.45, 0.0, 0.05)
    steel = material("Screw", (0.60, 0.58, 0.54), 1.0, 0.34)
    base = material("Chassis", (0.010, 0.009, 0.012), 0.0, 0.6)

    R, KH = G.KNOB

    def knob(px, py):
        x, y = wx(px), wy(py, Z)
        h = KH
        lathe(scene, "Knob skirt", x, y, Z, [
            (0, 0.965 * R, 0), (0.03 * h, R, 0), (0.09 * h, R, 0),
            (0.13 * h, 0.95 * R, 0), (0.22 * h, 0.76 * R, 0), (0.24 * h, 0.70 * R, 0),
        ], black)
        lathe(scene, "Knob grip", x, y, Z, [
            (0.20 * h, 0.735 * R, 0), (0.25 * h, 0.735 * R, 1),
            (0.86 * h, 0.70 * R, 1), (0.90 * h, 0.695 * R, 0),
        ], black, flutes=40, depth=0.045, seg=360)
        lathe(scene, "Knob collar", x, y, Z, [
            (0.89 * h, 0.70 * R, 0), (0.95 * h, 0.70 * R, 0),
            (0.995 * h, 0.655 * R, 0), (1.0 * h, 0.60 * R, 0),
        ], collar)
        lathe(scene, "Knob cap", x, y, Z, [
            (0.99 * h, 0.61 * R, 0), (1.012 * h, 0.585 * R, 0),
            (1.008 * h, 0.40 * R, 0), (1.004 * h, 0.02 * R, 0),
        ], captop)

    def window(q):
        x0, y0, x1, y1 = q
        slab("Well", x0 - 2, y0 - 2, x1 + 2, y1 + 2, Z + 0.004, 0.02, slot, 0)
        slab("Glass", x0, y0, x1, y1, Z + 0.012, 0.02, glass, 0)
        w = 4
        for a in ((x0 - w, y0 - w, x1 + w, y0), (x0 - w, y1, x1 + w, y1 + w),
                  (x0 - w, y0 - w, x0, y1 + w), (x1, y0 - w, x1 + w, y1 + w)):
            slab("Rim", *a, Z + 0.045, 0.06, rim, 0.014, 3)

    def big_glass(q):
        x0, y0, x1, y1 = q
        slab("Big well", x0 - 3, y0 - 3, x1 + 3, y1 + 3, Z + 0.005, 0.02, slot, 0)
        slab("Big glass", x0, y0, x1, y1, Z + 0.014, 0.02, lens, 0)
        b = 6
        for a in ((x0 - b, y0 - b, x1 + b, y0), (x0 - b, y1, x1 + b, y1 + b),
                  (x0 - b, y0 - b, x0, y1 + b), (x1, y0 - b, x1 + b, y1 + b)):
            slab("Big bezel", *a, Z + 0.065, 0.09, bezel, 0.020, 4)

    def key(name, q):
        x0, y0, x1, y1 = q
        slab("Key well", x0 - 4, y0 - 4, x1 + 4, y1 + 4, Z + 0.006, 0.02, slot, 0)
        k = page.keys[name]
        base = srgb(k["on" if lit else "off"])
        pic = "key_%s_%s%s.png" % (page_name, name, "_on" if lit else "")
        m = projected(material("Key " + name, base, 0.0, 0.55, 0.0, 0.2), pic, x0, y0, x1 - x0, y1 - y0,
                      Z + 0.12, top_only=base, emit=0.10 if lit else 0.0)
        slab("Key cap", x0, y0, x1, y1, Z + 0.12, 0.14, m, 0.040, 6)

    def screw(px, py, r=0.075):
        x, y = wx(px), wy(py, Z)
        lathe(scene, "Screw", x, y, Z, [
            (0, r, 0), (0.02, r, 0), (0.035, 0.8 * r, 0), (0.04, 0.5 * r, 0), (0.04, 0.01, 0),
        ], steel, seg=48)
        box("Screw slot", (x, y, Z + 0.04), (1.5 * r, 0.22 * r, 0.02), slot, 0)

    def area(name, loc, power, color, size, height, aim=(0, 0, 0.3)):
        bpy.ops.object.light_add(type="AREA", location=loc)
        o = bpy.context.object
        o.name = name
        o.rotation_euler = (Vector(aim) - o.location).to_track_quat("-Z", "Y").to_euler()
        o.data.energy, o.data.color = power, color
        o.data.shape = "RECTANGLE"
        o.data.size, o.data.size_y = size, height

    slab("Chassis", -120, -120, G.W + 120, G.H + 160, 0.10, 0.4, base, 0)
    panel_m = grain(
        projected(material("Limestone panel", PANEL, 0.0, 0.72, 0.0, 0.12),
                  "print_%s.png" % page_name.lower(), 0, 0, G.W, G.H, Z, top_only=PANEL),
        260.0, 0.05,
    )
    slab("Panel", G.CHEEK - 2, -60, G.W - G.CHEEK + 2, G.H + 90, Z, 0.30, panel_m, 0.02, 3)
    wood = walnut()
    slab("Cheek L", -80, -90, G.CHEEK, G.H + 140, Z + 0.34, 0.9, wood, 0.06, 8)
    slab("Cheek R", G.W - G.CHEEK, -90, G.W + 80, G.H + 140, Z + 0.34, 0.9, wood, 0.06, 8)

    for c in page.cells:
        knob(*c.knob)
        window(c.window)
    for q in page.glasses:
        big_glass(q)
    for name, k in page.keys.items():
        key(name, k["box"])
    screw(50, G.HEADER_Y)
    screw(G.W - 50, G.HEADER_Y)

    # Studio 4-point lighting (warm key + soft front + cool cyan-tinted rim right + subtle back strip)
    area("Key softbox", (-8, 6, 15), 760, (1.0, 0.97, 0.92), 9, 6)
    area("Front fill", (2, -12, 9), 300, (1.0, 0.98, 0.96), 14, 4)
    area("Right edge", (12, 2, 7), 230, (0.90, 0.95, 1.0), 4, 8)
    area("Back strip", (0, 10, 7), 220, (1.0, 0.95, 0.88), 13, 1.2)

    bpy.ops.object.camera_add(location=(0, -ST * 40, CT * 40), rotation=(T, 0, 0))
    cam = bpy.context.object
    cam.data.type = "ORTHO"
    cam.data.ortho_scale = G.W / G.PPU
    cam.data.clip_end = 500
    scene.camera = cam

    (OUT / "pointer.json").write_text(json.dumps(dict(
        dy=round(-KH * 1.008 * ST * G.PPU, 2),
        rx=round(R * G.CAP * G.PPU, 2),
        ry=round(R * G.CAP * CT * G.PPU, 2),
    ), indent=1) + "\n")
    scene.render.filepath = str(OUT / ("plate_%s%s.png" % (page_name.lower(), "_lit" if lit else "")))
    bpy.ops.render.render(write_still=True)


for page in PAGES_TO_RENDER:
    print("Rendering 3D plate:", page.id, flush=True)
    render_page(page)
    if page.keys:
        render_page(page, True)
