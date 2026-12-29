#!/usr/bin/env python3
"""Draws the Fizmo panel on Eric's background (art/ewfop_bg.png) and writes ../skins. Needs Pillow and numpy.
Run after a native build (it reads build/params.json)."""
import json, math, os, shutil, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont
H = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(H); SDK = os.path.dirname(os.path.dirname(ROOT)); OUT = os.path.join(ROOT, "skins")
sys.path.insert(0, os.path.join(SDK, "tools"))
import gen_ui as G
PAR = json.load(open(os.path.join(ROOT, "build", "params.json"))); PAR = PAR if isinstance(PAR, list) else PAR["params"]
IDX = {p["name"]: i for i, p in enumerate(PAR)}
shutil.rmtree(OUT, ignore_errors=True); os.makedirs(OUT)
S = 4
INK = (236, 226, 242, 255); DIM = (206, 184, 218, 255); CY = "ff9fe6ea"; ACC = "ffc79bff"
def font(sz, w="SemiBold"):
    d = os.path.join(SDK, "tools", "fonts"); f = [x for x in os.listdir(d) if x.lower().startswith("titillium") and w.lower() in x.lower() and x.endswith(".ttf")] or [x for x in os.listdir(d) if x.lower().startswith("titillium") and "bold" in x.lower() and x.endswith(".ttf")]
    return ImageFont.truetype(os.path.join(d, sorted(f, key=len)[0]), sz)
def save(im, n): im.save(os.path.join(OUT, n), optimize=True); return n
def glow(size, draw, blur):
    l = Image.new("RGBA", size, (0, 0, 0, 0)); draw(ImageDraw.Draw(l)); return l.filter(ImageFilter.GaussianBlur(blur))

# ---- knobs ---------------------------------------------------------------------------------------------------------
FR = 64
def knob(px, bipolar):
    n = px * S; c = n / 2; R = c * 0.70; yy, xx = np.mgrid[0:n, 0:n]; dx, dy = xx - c + .5, yy - c + .5; r = np.hypot(dx, dy); a = np.arctan2(dy, dx)
    base = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    base.alpha_composite(glow((n, n), lambda d: d.ellipse([c - R, c - R + n * .05, c + R, c + R + n * .05], fill=(0, 0, 0, 190)), n * .025))
    body = np.zeros((n, n, 4), np.uint8); m = r <= R; shade = np.clip(44 - 26 * (dy / R), 14, 70); body[..., 0] = body[..., 1] = shade; body[..., 2] = np.clip(shade + 3, 0, 255); body[..., 3] = m * 255
    base.alpha_composite(Image.fromarray(body)); d = ImageDraw.Draw(base); d.ellipse([c - R, c - R, c + R, c + R], outline=(8, 8, 10, 255), width=S)
    for i in range(36):
        t = i * math.pi / 18; d.line([c + math.cos(t) * R * .90, c + math.sin(t) * R * .90, c + math.cos(t) * R * .98, c + math.sin(t) * R * .98], fill=(10, 10, 12, 255), width=max(1, S // 2))
    q = R * .70; v = 158 + 58 * np.cos(2 * a + .9) + 22 * np.cos(5 * a) + 10 * np.sin(r * 1.1); cap = np.zeros((n, n, 4), np.uint8); v = np.clip(v, 80, 238)
    cap[..., 0] = v; cap[..., 1] = v; cap[..., 2] = np.clip(v + 5, 0, 255); cap[..., 3] = (r <= q) * 255; base.alpha_composite(Image.fromarray(cap)); d.ellipse([c - q, c - q, c + q, c + q], outline=(30, 30, 34, 255), width=max(2, S // 2))
    fr = []; dots = 21; D = c * .90; dr = max(1.05, px * .023) * S
    for f in range(FR):
        t = f / (FR - 1); im = base.copy(); on, off = [], []
        for i in range(dots):
            u = i / (dots - 1); lit = (min(.5, t) - .026 <= u <= max(.5, t) + .026) if bipolar else (u <= t + .001 and t > 0)
            g = math.radians(-225 + 270 * u); (on if lit else off).append((c + math.cos(g) * D, c + math.sin(g) * D))
        im.alpha_composite(glow((n, n), lambda d: [d.ellipse([x - dr * 1.7, y - dr * 1.7, x + dr * 1.7, y + dr * 1.7], fill=(190, 120, 255, 210)) for x, y in on], dr * .8)); d = ImageDraw.Draw(im)
        for x, y in off: d.ellipse([x - dr * .8, y - dr * .8, x + dr * .8, y + dr * .8], fill=(150, 112, 170, 150))
        for x, y in on: d.ellipse([x - dr, y - dr, x + dr, y + dr], fill=(246, 230, 255, 255))
        g = math.radians(-225 + 270 * t); d.line([c + math.cos(g) * R * .52, c + math.sin(g) * R * .52, c + math.cos(g) * R * .97, c + math.sin(g) * R * .97], fill=(255, 255, 255, 255), width=int(px * .055 * S))
        fr.append(im.resize((px, px), Image.LANCZOS))
    st = Image.new("RGBA", (px, px * FR)); [st.paste(f, (0, i * px)) for i, f in enumerate(fr)]
    return save(st, "knob_%s_%d.png" % ("bi" if bipolar else "uni", px))
SM, BG = 58, 74
K = {(z, b): knob(z, b) for z in (SM, BG) for b in (False, True)}

# ---- lamps, buttons, digits ----------------------------------------------------------------------------------------
def lamp(name, w, h, bar=False):
    st = Image.new("RGBA", (w, h * 2), (0, 0, 0, 0))
    for f in (0, 1):
        im = Image.new("RGBA", (w * S, h * S), (0, 0, 0, 0)); c = (w * S / 2, h * S / 2); a, b = ((8 * S, 1.8 * S) if bar else (2.9 * S, 2.9 * S))
        if f:
            im.alpha_composite(glow(im.size, lambda d: d.ellipse([c[0] - a * 1.7, c[1] - b * 1.9, c[0] + a * 1.7, c[1] + b * 1.9], fill=(196, 120, 255, 230)), 2.2 * S)); fill = (250, 238, 255, 255)
        else: fill = (40, 30, 46, 255) if not bar else (52, 46, 58, 255)
        d = ImageDraw.Draw(im); d.rounded_rectangle([c[0] - a, c[1] - b, c[0] + a, c[1] + b], radius=b, fill=fill, outline=None if f else (14, 10, 16, 255), width=S // 2)
        st.paste(im.resize((w, h), Image.LANCZOS), (0, f * h))
    return save(st, name)
LB, LD = lamp("lamp_bar.png", 32, 16, True), lamp("lamp_dot.png", 18, 18)
BW, BH = 48, 30; HW, HH = 58, 52
def face(d, x, y):
    x0, y0 = (x - BW / 2) * S, (y - BH / 2) * S; d.rounded_rectangle([x0 - S, y0 - S, x0 + BW * S + S, y0 + BH * S + 2 * S], 5 * S, fill=(12, 8, 14, 255)); d.rounded_rectangle([x0, y0, x0 + BW * S, y0 + BH * S], 4 * S, fill=(46, 46, 50, 255)); d.rounded_rectangle([x0 + S, y0 + 2 * S, x0 + BW * S - S, y0 + BH * S - S], 3 * S, fill=(34, 34, 37, 255)); d.line([x0 + 4 * S, y0 + S, x0 + BW * S - 4 * S, y0 + S], fill=(92, 92, 98, 255), width=S // 2)
im = Image.new("RGBA", (HW * S, HH * 2 * S), (0, 0, 0, 0)); d = ImageDraw.Draw(im); x0, y0 = (HW - BW) / 2 * S, (HH + (HH - BH) / 2) * S; d.rounded_rectangle([x0, y0, x0 + BW * S, y0 + BH * S], 4 * S, fill=(214, 160, 255, 120), outline=(240, 220, 255, 255), width=S)
PRESS = save(im.resize((HW, HH * 2), Image.LANCZOS), "press.png"); CLEAR = save(Image.new("RGBA", (HW, HH), (0, 0, 0, 0)), "clear.png")
DW, DH = 32, 50
def digit(bits):
    im = Image.new("RGBA", (DW * S, DH * S), (0, 0, 0, 0)); a, b, w, h = 4 * S, 3 * S, (DW - 10) * S, (DH - 6) / 2 * S
    seg = [((0, h), (w, h)), ((w, h), (w, 2 * h)), ((w, 0), (w, h)), ((0, 0), (w, 0)), ((0, 0), (0, h)), ((0, h), (0, 2 * h)), ((0, 2 * h), (w, 2 * h))]
    def draw(d, lit, col, wd):
        for i, (p, q) in enumerate(seg):
            if bool(bits >> i & 1) != lit: continue
            p, q = [(a + u - (v - 2 * h) * .0, b + v) for u, v in (p, q)]; L = math.hypot(q[0] - p[0], q[1] - p[1]); e = 1.7 * S; ux, uy = (q[0] - p[0]) / L, (q[1] - p[1]) / L
            d.line([p[0] + ux * e, p[1] + uy * e, q[0] - ux * e, q[1] - uy * e], fill=col, width=int(wd * S))
    draw(ImageDraw.Draw(im), False, (70, 56, 84, 120), 2.4); im.alpha_composite(glow(im.size, lambda d: draw(d, True, (90, 220, 230, 170), 4.5), 1.6 * S)); draw(ImageDraw.Draw(im), True, (190, 250, 250, 255), 2.8)
    return im.resize((DW, DH), Image.LANCZOS)
st = Image.new("RGBA", (DW, DH * 128)); [st.paste(digit(i), (0, i * DH)) for i in range(128)]; DIG = save(st, "digit.png")

# ---- layout ----------------------------------------------------------------------------------------------------------
RT = ["Realtime %d" % i for i in range(1, 6)]; RX = (566, 725, 884, 1044, 1203); RY = 384
KNOBS = [("Volume", 50, 396, SM, 0, "")] + [(n, x, y, SM, b, l) for n, x, y, b, l in [
    ("Tune", 556, 92, 1, "Tune"), ("Pitch Amt", 676, 92, 1, "Amount"), ("Glide Time", 800, 92, 0, "Time"),
    ("Attack", 924, 92, 0, "Attack"), ("Decay", 984, 92, 0, "Decay"), ("Sustain", 1044, 92, 0, "Sustain"), ("Release", 1104, 92, 0, "Release"), ("Level", 1176, 92, 0, "Level"), ("Pan", 1238, 92, 1, "Pan"),
    ("Wave", 556, 262, 0, "Select"), ("Wave Amt", 676, 262, 1, "Amount"), ("Cutoff", 748, 262, 0, "Cutoff"), ("Resonance", 814, 262, 0, "Reso"), ("Filter Amt", 948, 262, 1, "Amount"), ("Mod Speed", 1238, 262, 0, "Speed"),
    ("FX Mix", 424, 396, 0, "Mix"), ("Arp Value", 424, 530, 0, "Value")]] + [(n, x, RY, BG, 1, "") for n, x in zip(RT, RX)]
# button: parameter, centre, caption, where the caption goes, lamp number (1-based) or 0
B = [("Sound 1", 270, 68, "1", "r", 1), ("Sound 2", 270, 122, "2", "r", 2), ("Sound 3", 270, 176, "3", "r", 3), ("Sound 4", 270, 230, "4", "r", 4),
     ("Compare", 348, 68, "Compare", "b", 9), ("Save", 348, 144, "Save", "b", 10), ("MIDI Edit", 414, 68, "Edit", "b", 11), ("MIDI Dump", 414, 144, "Dump", "b", 12),
     ("Osc 1", 480, 68, "1", "b", 5), ("Osc 2", 480, 144, "2", "b", 6), ("Effect Bus", 480, 244, "Select", "b", 0),
     ("Bank", 46, 278, "Bank", "b", 0), ("- No", 120, 278, "- / No", "b", 0), ("+ Yes", 194, 278, "+ / Yes", "b", 0),
     ("Pitch Mod", 616, 100, "Mod", "b", 0), ("Mono", 740, 100, "Mono", "b", 24), ("Env Select", 864, 110, "Select", "b", 0), ("Env Mode", 924, 164, "Mode", "r", 0), ("Env Velocity", 1044, 164, "Velocity", "r", 20),
     ("Wave Mod", 616, 270, "Mod", "b", 0), ("Filter Env", 882, 236, "Envelope", "b", 21), ("Filter Mod", 882, 290, "Mod", "b", 22), ("Filter Keys", 1014, 262, "Keyboard", "b", 23),
     ("Mod Select", 1098, 286, "Select", "b", 0), ("Mod Shape", 1168, 262, "Shape", "b", 0),
     ("Insert", 202, 368, "Insert", "l", 13), ("Reverb", 202, 424, "Reverb", "l", 14), ("Variation +", 302, 368, "+", "r", 0), ("Variation -", 302, 424, "-", "r", 0),
     ("Arp Tap", 44, 530, "Tap", "b", 0), ("Arp On", 114, 530, "On/Off", "b", 15), ("Arp Keyboard", 184, 530, "Keyboard", "b", 16), ("Arp Range", 254, 530, "Range", "b", 0), ("Arp Mode", 324, 530, "Mode", "b", 0)]
DOTS = [(17, 884, 50, "Pitch"), (18, 884, 65, "Filter"), (19, 884, 80, "Amp"), (26, 1118, 230, "Noise"), (25, 1118, 248, "LFO")]
HEAD = [("PRESET", 12, 34), ("SOUND", 246, 34), ("MIDI", 390, 34), ("OSC", 458, 34), ("PITCH", 530, 34), ("GLIDE", 716, 34), ("ENVELOPE", 838, 30), ("AMPLITUDE", 1148, 34),
        ("FX BUS", 452, 210), ("WAVE", 530, 212), ("FILTER", 722, 212), ("MODULATION", 1066, 212), ("VOLUME", 14, 340), ("EFFECTS", 124, 340), ("ARPEGGIATOR", 14, 488)]
RULE = [(236, 26, 256), (382, 26, 170), (448, 26, 170), (518, 26, 184), (708, 26, 134), (830, 26, 184), (1140, 26, 134), (442, 204, 278), (518, 204, 322), (712, 204, 322), (1056, 204, 322), (112, 332, 458)]
SCR = (12, 50, 214, 196)                                   # the display

bg = Image.open(os.path.join(H, "art", "ewfop_bg.png")).convert("RGBA"); big = bg.resize((1280 * S, 628 * S), Image.LANCZOS); lay = Image.new("RGBA", big.size, (0, 0, 0, 0)); d = ImageDraw.Draw(lay)
def text(x, y, t, sz, col=INK, anchor="mm", w="SemiBold"): d.text((x * S, y * S), t, font=font(int(sz * S), w), fill=col, anchor=anchor)
for x, a, b in RULE: d.line([x * S, a * S, x * S, b * S], fill=(200, 170, 214, 150), width=S)
for t, x, y in HEAD: text(x, y, t, 17, INK, "lm", "Bold")
text(530, 341, "REALTIME CONTROL", 11.5, INK, "lm", "Bold")
for n, x, y, z, b, l in KNOBS:
    if l: text(x, y + 39, l, 14.5, DIM)
for n, x, y, l, w, k in B:
    face(d, x, y)
    if w == "b": text(x, y + 26, l, 14.5, DIM)
    elif w == "r": text(x + 31, y, l, 17 if len(l) < 3 else 14.5, DIM, "lm")
    elif w == "l": text(x - 31, y, l, 14.5, DIM, "rm")
for k, x, y, l in DOTS: text(x - 11, y, l, 13, DIM, "rm")
text(170, 35, "Bank  1", 13, DIM, "rm"); text(204, 35, "2", 13, DIM, "rm"); text(202, 450, "Select", 14.5, DIM); text(302, 450, "Variation", 14.5, DIM)
text(1246, 520, "FATZO", 84, (236, 226, 242, 235), "rm", "Bold")
x, y, w, h = SCR; d.rounded_rectangle([(x - 3) * S, (y - 3) * S, (x + w + 3) * S, (y + h + 3) * S], 6 * S, fill=(10, 7, 14, 255)); d.rounded_rectangle([x * S, y * S, (x + w) * S, (y + h) * S], 4 * S, fill=(24, 18, 34, 255))
big.alpha_composite(lay)
art = Image.open(os.path.join(H, "art", "display_wave.png")).convert("RGB"); a = np.asarray(art).astype(float); lum = np.clip((a.max(2) - 62) / 90, 0, 1); a = np.dstack([a, lum * 255]).astype(np.uint8)
wave = Image.fromarray(a).resize((139 * S, 82 * S), Image.LANCZOS); big.alpha_composite(wave, ((x + 70) * S, (y + 72) * S))
d = ImageDraw.Draw(big); d.line([(x + 8) * S, (y + 35) * S, (x + w - 8) * S, (y + 35) * S], fill=(110, 90, 130, 255), width=S // 2)
save(big.resize((1280, 628), Image.LANCZOS).convert("RGB"), "bg.png")

# ---- the skin --------------------------------------------------------------------------------------------------------
par = lambda n: [("Data", "Parameter %d" % IDX[n])]
def img(name, f, rect, frames=None, remap=()):
    data = G.obj(("version", 2), ("imageType", "FilmStrip" if frames else "Regular"), ("colour", "0"), ("image", f), *([("numFrames", frames), ("handleName", "Data")] if frames else []))
    return G.entry(name, "Image", data, "%d %d %d %d" % rect, "No", "Show", "Always", remap)
def lab(name, kind, colour, h, rect, just="left verticallyCentred", weight="Regular", remap=()): return G.entry(name, "Label", G.label_data(kind, colour, h, just, weight=weight), "%d %d %d %d" % rect, "No", "Show", "Always", remap)
HALF = G.focus_data(ACC); defs = {}
for (z, b), f in K.items():
    foc = G.entry("focus", "Focus", G.obj(("version", 1), ("backgroundColour", "00ffffff"), ("outlineColour", ACC), ("backgroundInset", 0.0), ("outlineThickness", 1.5)), "0 0 %d %d" % (z, z), "No", "Show", "WhenFocussed")
    defs["knob_%d_%d" % (z, b)] = G.component_definition(G.control_actions("knob overlay bipolar" if b else "knob overlay"), [foc, G.entry("knob", "Knob", G.knob_filmstrip_data(f, FR), "0 0 %d %d" % (z, z), "No", "Show", "Always")], "00000000")
defs["push"] = G.component_definition([], [img("lit", PRESS, (0, 0, HW, HH), 2), G.entry("hit", "Button", G.button_data(CLEAR, CLEAR, 1, 2), "0 0 %d %d" % (HW, HH), "No", "Show", "Always")], "0")
defs["screen"] = G.component_definition(G.control_actions("menu overlay"), [G.entry("focus", "Focus", G.obj(("version", 1), ("backgroundColour", "00ffffff"), ("outlineColour", ACC), ("backgroundInset", 0.0), ("outlineThickness", 1.5)), "0 0 %d %d" % SCR[2:], "No", "Show", "WhenFocussed")], "00000000")
style = {"background": "ff1c1126"}
defs["knob overlay"] = G.overlay_component("KnobOverlay", G.knob_overlay_data(False), style["background"]); defs["knob overlay bipolar"] = G.overlay_component("KnobOverlay", G.knob_overlay_data(True), style["background"]); defs["menu overlay"] = G.overlay_component("MenuOverlay", G.menu_overlay_data(), style["background"])
use = lambda name, ty, rect, p, foc="Yes": G.entry(name, ty, G.slider_data(), "%d %d %d %d" % rect, foc, "Show", "Always", par(p))
e = [img("bg", "bg.png", (0, 0, 1280, 628))]
x, y, w, h = SCR
e.append(lab("line", "Value", CY, 26.0, (x + 8, y + 2, w - 12, 32), weight="Bold", remap=par("Preset Name")))
for i in range(4): e.append(img("digit%d" % i, DIG, (x + 6 + i * 34, y + 41, DW, DH), 128, par("Digit %d" % (i + 1))))
e.append(lab("edit", "Value", "ffd6bfe8", 19.0, (x + 8, y + h - 53, w - 12, 24), remap=par("Editing"))); e.append(lab("wave", "Value", "ffffffff", 23.0, (x + 8, y + h - 30, w - 12, 28), remap=par("Wave Name")))
e.append(use("screen", "screen", SCR, "Preset"))
for n, kx, ky, z, b, l in KNOBS: e.append(use(n, "knob_%d_%d" % (z, b), (kx - z // 2, ky - z // 2, z, z), n))
for n, bx, by, l, w_, k in B:
    if k: e.append(img("lamp %d" % k, LB, (bx - 16, by - 8, 32, 16), 2, par("Lamp %d" % k)))
for k, lx, ly, l in DOTS: e.append(img("lamp %d" % k, LD, (lx - 9, ly - 9, 18, 18), 2, par("Lamp %d" % k)))
for k, lx, t in ((7, 1, "1"), (8, 2, "2")): e.append(img("lamp %d" % k, LD, (180 - 9 + 34 * (lx - 1), 35 - 9, 18, 18), 2, par("Lamp %d" % k)))
for n, bx, by, l, w_, k in B: e.append(use(n, "push", (bx - HW // 2, by - HH // 2, HW, HH), n, "No"))
for n, bx in zip(RT, RX): e.append(lab(n + " value", "Value", CY, 20.0, (bx - 36, 421, 72, 24), "horizontallyCentred verticallyCentred", remap=par(n)))
for n, lx in (("CPU", 530), ("Voices", 660), ("Late Blocks", 800)):
    e.append(lab(n + " n", "Name", "ffd0b6de", 20.0, (lx, 556, 110, 28), remap=par(n))); e.append(lab(n + " v", "Value", "ffffffff", 20.0, (lx + {"CPU": 42, "Voices": 62, "Late Blocks": 104}[n], 556, 60, 28), remap=par(n)))
GROUPS = [RT[:4], ["Attack", "Decay", "Sustain", "Release"], ["Cutoff", "Resonance", None, "Filter Amt"], [RT[4], None, None, None]]
pos = {n: (kx, ky, z) for n, kx, ky, z, b, l in KNOBS}; rects = []
for g in GROUPS:
    if g[0] == "Cutoff": rects.append("716 206 264 114"); continue
    q = [pos[n] for n in g if n]; a = min(p[0] - p[2] / 2 - (2 if p[2] == BG else 0) for p in q); b = min(p[1] - p[2] / 2 for p in q); rects.append("%d %d %d %d" % (a, b, max(p[0] + p[2] / 2 + (2 if p[2] == BG else 0) for p in q) - a, max(p[1] + p[2] / 2 + (25 if p[2] == BG else 0) for p in q) - b))
q = {13 + c - 4 * r: IDX[n] for c, g in enumerate(GROUPS) for r, n in enumerate(g) if n}; q = G.Obj(("Q-Link %d" % i, q.get(i, -1)) for i in range(1, 17))
tab = G.obj(("version", 1), ("tabName", "PANEL"), ("fnKeyIndex", 0), ("fnKeySubIndex", 0), ("componentDefinition", G.component_definition([], e, "ff0a0a0b")), ("qlinkBoundsData", rects))
tui = G.obj(("pageData", G.obj(("version", 1), ("componentDefinitions", G.obj(("version", 2), ("importFiles", []), ("localComponentDefinitions", [G.obj(("key", k), ("value", v)) for k, v in defs.items()]))),
      ("replacementStrings", [G.obj(("key", "Parameter %d" % IDX["Preset"]), ("value", PAR[IDX["Preset"]]["choices"]))] + [G.obj(("key", "Parameter %d" % IDX[b[0]]), ("value", ["Off", "On"])) for b in B]), ("info", G.obj(("version", 1), ("type", "CompleteDescription"))), ("tabs", [tab]))))
open(os.path.join(OUT, "TUI.json"), "w").write(G.dump_json(tui) + "\n")
ql = G.obj(("version", 4), ("info", G.obj(("version", 1), ("type", "CompleteDescription"))), ("Screen Mode Q-Links", G.obj(("version", 4), ("map", [G.obj(("Tab", 1), ("SubTab", 1), ("Bank Direction", "Column"), ("Q-Links", q))]))), ("Program Mode Q-Links", q))
open(os.path.join(OUT, "Q-Links.json"), "w").write(G.dump_json(ql) + "\n")
print(len(e), "components,", sum(os.path.getsize(os.path.join(OUT, f)) for f in os.listdir(OUT)) // 1024, "KB")
