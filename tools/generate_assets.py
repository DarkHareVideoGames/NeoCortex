#!/usr/bin/env python3
"""Generate the original NeoCortex artwork, firmware assets and contact sheet."""
import argparse
import hashlib
import json
import sys
from pathlib import Path

from PIL import Image, ImageColor, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "designer"))
from compiler import encode_image

S = 4
FAMILIES = {
    "gate": "#60706a", "compressor": "#54724b", "overdrive": "#98703c",
    "distortion": "#943943", "fuzz": "#8f534a", "boost": "#ac7a35",
    "eq": "#3e678f", "chorus": "#296e78", "phaser": "#91723f",
    "flanger": "#61518d", "tremolo": "#8b4960", "delay": "#43668b",
    "reverb": "#39746b", "pitch": "#8b6434", "utility": "#566070",
    "wah": "#685b53", "filter": "#456e80", "doubler": "#635976",
    "empty": "#303438", "generic": "#4c535a", "cap": "#793c3b", "cab": "#454e5a",
}
ICONS = ("save", "bluetooth", "lock", "settings", "settings-neo", "back", "warning", "add",
         "connected", "disconnected")


def shade(color, factor):
    return tuple(min(255, round(n * factor)) for n in ImageColor.getrgb(color))


class Art:
    def __init__(self, size):
        self.image = Image.new("RGBA", tuple(n * S for n in size))
        self.draw = ImageDraw.Draw(self.image)

    def rect(self, xy, fill, radius=0, edge=None):
        self.draw.rounded_rectangle(tuple(round(n*S) for n in xy), radius*S, fill, edge, S)

    def circle(self, x, y, radius, fill, edge=None):
        self.draw.ellipse(tuple(round(n*S) for n in (x-radius,y-radius,x+radius,y+radius)),
                          fill, edge, S)

    def line(self, points, color, width=1):
        self.draw.line([(round(x*S), round(y*S)) for x,y in points], color, round(width*S))

    def screw(self, x, y):
        self.circle(x, y, 1.65, "#7b8286", "#282b2e")
        self.line([(x-0.8,y+0.5),(x+0.8,y-0.5)], "#26292c", 0.6)

    def knob(self, x, y, r):
        self.circle(x, y+0.8, r+0.2, "#111215")
        self.circle(x, y, r, "#34383c", "#707579")
        self.line([(x,y-1),(x+1,y-r+1)], "#c5c6c3", 0.65)


def pedal(name, size):
    w, h = size
    color = FAMILIES[name]
    a = Art(size)
    a.rect((2,2,w-2,h-1), "#111214", 5)
    a.rect((2,1,w-3,h-4), shade(color, 0.76), 5, "#616568")
    a.rect((5,5,w-6,h-9), shade(color, 0.92), 3, shade(color, 1.28))
    a.rect((7,8,w-8,20), shade(color, 0.62), 2)
    if name == "empty":
        a.line([(w/2-5,36),(w/2+5,36)], "#979da0", 1.5)
        a.line([(w/2,31),(w/2,41)], "#979da0", 1.5)
    else:
        for i in range(2 if w < 40 else 3):
            a.knob(11+i*(w-22)/max(1,(1 if w < 40 else 2)), 14, 3.2)
        a.circle(w/2, h-15, 5, "#363a3e", "#8d9297")
        a.circle(w/2, h-16, 2.8, "#b9bdbe", "#65696b")
    for x in (6,w-7):
        a.screw(x, h-8)
    return a


def amp(name, size):
    w, h = size
    colors = {"modern": "#783c36", "classic": "#836745", "clean": "#576974", "capture": "#555b60"}
    color = colors[name]
    a = Art(size)
    a.rect((12,0,w-13,8), "#1c1e20", 3, "#45494d")
    a.rect((1,5,w-2,h-3), "#26282b", 4, "#585b5c")
    a.rect((5,9,w-6,h-7), "#111415", 2)
    for y in range(12, h-18, 3):
        a.line([(7,y),(w-8,y)], "#2b3030")
    a.rect((5,h-18,w-6,h-7), color, 1, "#77716a")
    for i in range(7):
        a.knob(w-12-i*10, h-12, 3)
    a.line([(10,h-13),(27,h-13)], "#d1cec6", 1.5)
    for x in (5,w-6):
        a.screw(x,8)
    return a


def cabinet(count, size):
    w, h = size
    a = Art(size)
    a.rect((1,1,w-2,h-3), "#27292b", 4, "#63666a")
    a.rect((6,6,w-7,h-8), "#1c1e20", 3, "#414549")
    centers = {1: [(41,40)], 2: [(23,40),(58,40)], 4: [(23,23),(58,23),(23,57),(58,57)]}
    for x,y in centers[count]:
        a.circle(x,y,25 if count == 1 else 14,"#2b2e2f","#3d4041")
        a.circle(x,y,7 if count == 1 else 5,"#222426","#343535")
    for y in range(8,h-9,2):
        a.line([(8,y),(w-9,y)], "#212324", 0.7)
    for x in range(8,w-8,2):
        a.line([(x,8),(x,h-10)], "#27292a", 0.5)
    for x in (5,w-6):
        for y in (5,h-7):
            a.screw(x,y)
    return a


def icon(name, size):
    a = Art(size)
    white = "white"
    if name == "settings-neo":
        points = [(8,1),(12,1),(13,4),(16,4),(18,6),(17,9),(19,11),(18,14),
                  (15,14),(14,18),(11,19),(9,17),(6,18),(4,16),(5,13),(2,11),
                  (2,8),(5,7),(5,4),(8,4)]
        a.draw.polygon([(x*S,y*S) for x,y in points], fill=white)
        a.circle(10,10,3,(0,0,0,0))
        return a
    paths = {
        "save": [[(3,3),(14,3),(17,6),(17,17),(3,17),(3,3)],
                 [(6,3),(6,8),(13,8),(13,3)], [(6,17),(6,12),(14,12),(14,17)]],
        "bluetooth": [[(5,5),(15,14),(10,18),(10,2),(15,6),(5,15)]],
        "lock": [[(5,9),(5,17),(15,17),(15,9),(5,9)],[(7,9),(7,5),(10,3),(13,5),(13,9)]],
        "settings": [[(10,2),(10,6)],[(10,14),(10,18)],[(2,10),(6,10)],[(14,10),(18,10)],
                     [(4,4),(7,7)],[(13,13),(16,16)],[(4,16),(7,13)],[(13,7),(16,4)]],
        "back": [[(9,4),(3,10),(9,16)],[(3,10),(17,10)]],
        "warning": [[(10,2),(18,17),(2,17),(10,2)],[(10,7),(10,11)],[(10,14),(10,15)]],
        "add": [[(4,10),(16,10)],[(10,4),(10,16)]],
        "connected": [[(4,10),(8,14),(16,6)]],
        "disconnected": [[(5,5),(15,15)],[(15,5),(5,15)]],
    }
    for path in paths[name]:
        a.line(path, white, 1.65)
    if name == "settings":
        a.circle(10,10,5,None,white)
    return a


def write_generated(path, data, previous):
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.exists() and path.read_bytes() != data:
        if hashlib.sha256(path.read_bytes()).hexdigest() != previous.get(str(path.relative_to(ROOT))):
            raise SystemExit(f"Preserving modified file: {path}")
    path.write_bytes(data)
    return hashlib.sha256(data).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--budget-kib", type=int, default=150)
    args = parser.parse_args()
    base = ROOT / "designer/assets"
    manifest_path = base / "manifest.json"
    previous = json.loads(manifest_path.read_text()).get("generated", {}) if manifest_path.exists() else {}
    textures = [("pedals", name, pedal, (38 if name in ("cap","cab") else 48,72)) for name in FAMILIES]
    textures += [("amps", name, amp, (125,47)) for name in ("modern","classic","clean","capture")]
    textures += [("cabinets", str(count), lambda n,s: cabinet(int(n),s), (82,82)) for count in (1,2,4)]
    textures += [("icons", name, icon, (20,20)) for name in ICONS]
    sheet = Image.new("RGB", (720, ((len(textures)+5)//6)*110), "#101113")
    sheet_draw = ImageDraw.Draw(sheet)
    assets = {}
    generated = {}
    packed = {}
    arrays = ["// Generated by tools/generate_assets.py", "#pragma once", "#include <Arduino.h>",
              "namespace panel { namespace art {"]
    for i,(group,name,fn,size) in enumerate(textures):
        key = f"{group}-{name}"
        original = fn(name,size).image
        final = original.resize(size,Image.Resampling.LANCZOS)
        source = base / "source" / group / f"{name}.png"
        preview = base / "preview" / f"{key}.png"
        for path, image in ((source,original),(preview,final)):
            import io
            data = io.BytesIO()
            image.save(data, format="PNG", optimize=True)
            generated[str(path.relative_to(ROOT))] = write_generated(path,data.getvalue(),previous)
        fmt = "mono" if group == "icons" else "rgb565"
        info, _ = encode_image(final, dict(w=size[0],h=size[1],format=fmt))
        data, palette, mask = info[5:]
        raw = data + b"".join(int(c).to_bytes(2,"little") for c in palette) + mask
        if raw not in packed:
            packed[raw] = key
            arrays.append(f"const uint8_t {key.replace('-','_')}[] PROGMEM = {{")
            arrays.extend("    " + ", ".join(map(str,raw[j:j+24])) + "," for j in range(0,len(raw),24))
            arrays.append("};")
        assets[key] = dict(source=str(source.relative_to(base)), preview=str(preview.relative_to(base)),
                           width=size[0], height=size[1], format=fmt, bytes=len(raw),
                           pixels=len(data), palette=len(palette), mask=len(mask), resource=packed[raw])
        x, y = (i%6)*120, (i//6)*110
        thumbnail = final.copy()
        thumbnail.thumbnail((114,83))
        sheet.paste(thumbnail,(x+(120-thumbnail.width)//2,y+4),thumbnail)
        sheet_draw.text((x+60,y+92),key,fill="#dedede",anchor="mt")
    # The full reference library is optional. The layout compiler packs only selected resources.
    arrays.append("} }\n")
    header = ROOT / "include/generated/ui_assets.h"
    generated[str(header.relative_to(ROOT))] = write_generated(header,"\n".join(arrays).encode(),previous)
    import io
    out = io.BytesIO()
    sheet.save(out,format="PNG",optimize=True)
    contact = base / "preview/contact-sheet.png"
    generated[str(contact.relative_to(ROOT))] = write_generated(contact,out.getvalue(),previous)
    (base / "manifest.json").write_text(json.dumps(dict(budgetBytes=args.budget_kib*1024,
        referenceBytes=sum(map(len,packed)), assets=assets, generated=generated),indent=2)+"\n")
    print(f"{len(assets)} assets, {sum(map(len,packed))} B in the reference library")


if __name__ == "__main__":
    main()
