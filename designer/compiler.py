"""Validate project data and compile it to the fixed TFT_eSPI layout format."""
import argparse
import base64
import binascii
import hashlib
import io
import json
import re
import struct
import subprocess
import warnings
import xml.etree.ElementTree as ET
from pathlib import Path

from PIL import Image, ImageOps

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
CONTRACT = json.loads((HERE / "contract.json").read_text())
OUTPUT = ROOT / "include/generated/DesignerLayout.h"
WIDTH, HEIGHT = 320, 240
MAX_PIXELS = 4_194_304
Image.MAX_IMAGE_PIXELS = MAX_PIXELS
COLOR = re.compile(r"#[a-fA-F0-9]{6}")
ID = re.compile(r"[a-zA-Z0-9_-]{1,48}")
COLORS = ("color", "bg", "border", "activeColor", "activeBg", "activeBorder",
          "inactiveColor", "inactiveBg", "inactiveBorder", "pressedColor", "pressedBg", "pressedBorder")
BINDINGS = ("binding", "condition", "unless", "tint", "enabled")
ELEMENT_KEYS = set(COLORS + BINDINGS) | set(
    "id type x y w h text size font align valign radius visible locked touch action arg index asset crop format transparency key variant longAction longArg variants pulseMs pulseMin pulseMax maskTint dim footswitch yellowColor purpleColor successColor errorColor stroke segments gap scale triangles".split()
)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def integer(value, low, high, field):
    require(type(value) is int and low <= value <= high, f"{field}: esperado um inteiro entre {low} e {high}")
    return value


def choice(value, valid, field):
    require(isinstance(value, str) and value in valid, f"{field}: valor inválido")
    return value


def rectangle(value, width, height, field):
    require(isinstance(value, list) and len(value) == 4, f"{field}: esperados X, Y, largura e altura")
    x, y, w, h = value
    integer(x, 0, width - 1, field)
    integer(y, 0, height - 1, field)
    integer(w, 1, width - x, field)
    integer(h, 1, height - y, field)
    return value


def decode(encoded):
    require(isinstance(encoded, str), "Imagem inválida")
    try:
        return base64.b64decode(encoded, validate=True)
    except (ValueError, binascii.Error) as error:
        raise ValueError("Imagem com codificação base64 inválida") from error


def png(image):
    buffer = io.BytesIO()
    image.save(buffer, "PNG", optimize=True)
    return base64.b64encode(buffer.getvalue()).decode("ascii")


SVG_TAGS = set("svg g defs symbol use path rect circle ellipse line polyline polygon clipPath mask "
               "linearGradient radialGradient stop pattern title desc text tspan".split())
SVG_NS = "http://www.w3.org/2000/svg"
XLINK = "{http://www.w3.org/1999/xlink}"
XML = "{http://www.w3.org/XML/1998/namespace}"
URL = re.compile(r"url\(\s*['\"]?#[\w.-]+['\"]?\s*\)", re.I)


def convert_svg(raw):
    source = raw.decode("utf-8-sig")
    require("<!" not in source, "SVG com declarações XML ou entidades")
    try:
        root = ET.fromstring(source)
    except ET.ParseError as error:
        raise ValueError("SVG inválido") from error
    require(root.tag in ("svg", f"{{{SVG_NS}}}svg"), "Esperado um SVG")
    for node in root.iter():
        require(node.tag.removeprefix(f"{{{SVG_NS}}}") in SVG_TAGS, "SVG contém um elemento não suportado")
        for key, value in node.attrib.items():
            name = key.removeprefix(XLINK)
            if name == "href":
                require(re.fullmatch(r"#[\w.-]+", value), "SVG com referência externa")
            require(not (key.startswith(XML) and key.endswith("}base")), "SVG com base externa")
            clean = URL.sub("", value)
            require(not re.search(r"url\s*\(|@|\\", clean, re.I), "SVG com estilo ou referência externa")
    try:
        return subprocess.run(["rsvg-convert", "--width=640", "--height=640", "--keep-aspect-ratio"],
                              input=ET.tostring(root, encoding="utf-8"), capture_output=True, check=True, timeout=8).stdout
    except FileNotFoundError as error:
        raise ValueError("Instala rsvg-convert para importar SVG") from error
    except (subprocess.CalledProcessError, subprocess.TimeoutExpired) as error:
        raise ValueError("O SVG não pôde ser rasterizado") from error


def image_from(raw, formats):
    try:
        with warnings.catch_warnings():
            warnings.simplefilter("error", Image.DecompressionBombWarning)
            with Image.open(io.BytesIO(raw), formats=formats) as image:
                require(image.width * image.height <= MAX_PIXELS, "Imagem acima de 4 194 304 píxeis")
                return ImageOps.exif_transpose(image).convert("RGBA")
    except (OSError, Image.DecompressionBombWarning, Image.DecompressionBombError) as error:
        raise ValueError("Imagem inválida ou demasiado grande") from error


def import_image(name, data):
    require(isinstance(name, str) and len(name) <= 255, "Nome do ficheiro inválido")
    raw = original = decode(data)
    if name.lower().endswith(".svg"):
        raw = convert_svg(raw)
    image = image_from(raw, ["PNG", "JPEG", "WEBP"])
    data = png(image)
    return {"id": hashlib.sha256(original).hexdigest(), "asset": {
        "name": name, "png": data, "original": base64.b64encode(original).decode("ascii"), "w": image.width, "h": image.height,
    }}


def rgb565(value):
    rgb = int(value[1:], 16)
    return ((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x7E0) | ((rgb >> 3) & 31)


def rgb_tuple(value):
    return tuple(int(value[i:i+2], 16) for i in (1, 3, 5))


def unpack(value):
    r, g, b = value >> 11, (value >> 5) & 63, value & 31
    return (r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2)


def pack_bits(values, bits):
    pixels_per_byte = 8 // bits
    output = bytearray((len(values) + pixels_per_byte - 1) // pixels_per_byte)
    for i, value in enumerate(values):
        byte, offset = divmod(i, pixels_per_byte)
        output[byte] |= value << (8 - (1 + offset) * bits)
    return bytes(output)


def encode_image(image, element):
    w, h = element["w"], element["h"]
    crop = element.get("crop", [0, 0, image.width, image.height])
    x, y, cw, ch = rectangle(crop, image.width, image.height, "Recorte")
    rgba = image.crop((x, y, x + cw, y + ch)).resize((w, h), Image.Resampling.LANCZOS)
    transparency = element.get("transparency", "mask")
    key = rgb565(element.get("key", "#ff00ff"))
    pixels = rgba.get_flattened_data()
    colors = [((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3) for r, g, b, _ in pixels]
    opaque = [transparency == "none" or (alpha >= 128 and (transparency != "key" or c != key))
              for (*_, alpha), c in zip(pixels, colors)]
    bits = {"rgb565": 16, "mono": 1, "indexed4": 4, "indexed8": 8}[element.get("format", "rgb565")]
    palette = ()
    if bits == 16:
        data = struct.pack(f"<{len(colors)}H", *colors)
    else:
        if bits == 1:
            palette = (0, 65535)
            indices = list(rgba.convert("L").point(lambda value: int(value >= 128)).get_flattened_data())
        else:
            # Exclude invisible pixels from quantization so they cannot consume palette entries.
            samples = [unpack(color) for color, show in zip(colors, opaque) if show]
            source = Image.new("RGB", (max(1, len(samples)), 1))
            source.putdata(samples or [(0, 0, 0)])
            quantized = source.quantize(colors=(1 << bits) - (transparency == "key"))
            raw_palette = quantized.getpalette()
            palette = tuple((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)
                            for r, g, b in zip(raw_palette[::3], raw_palette[1::3], raw_palette[2::3]))
            values = iter(quantized.get_flattened_data())
            indices = [next(values) if show else 0 for show in opaque]
        colors = [palette[i] for i in indices]
        if transparency == "key":
            # Use a reserved palette entry to represent transparency. For monochrome,
            # switch to the one-bit mask to retain both visible colours.
            if bits == 1:
                transparency = "mask"
            else:
                key = next(value for value in range(65536) if value not in palette)
                indices = [i if show else len(palette) for i, show in zip(indices, opaque)]
                palette += (key,)
        data = pack_bits(indices, bits)
    if transparency == "key" and bits == 16:
        data = struct.pack(f"<{len(colors)}H", *(color if show else key for color, show in zip(colors, opaque)))
    use_key = transparency == "key"
    mask = pack_bits(opaque, 1) if transparency == "mask" and not all(opaque) else b""
    preview = Image.new("RGBA", (w, h))
    preview.putdata([(*unpack(c), 255 if show else 0) for c, show in zip(colors, opaque)])
    return (w, h, bits, key if use_key else 0, use_key, data, palette, mask), preview


def validate(project):
    require(isinstance(project, dict) and type(project.get("version")) is int and project["version"] == 1,
            "Versão de projeto inválida")
    screens, assets, grid = (project.get(key) for key in ("screens", "assets", "grid"))
    require(isinstance(grid, dict), "Configuração da grelha inválida")
    integer(grid.get("size"), 2, 64, "Grelha")
    require(type(grid.get("visible")) is bool and type(grid.get("snap")) is bool, "Configuração da grelha inválida")
    require(isinstance(screens, dict) and screens.keys() <= CONTRACT["screens"].keys()
            and CONTRACT["screens"].keys() - screens.keys() <= {"Menu", "Selection", "Footswitches", "TunerStrobe", "TunerDigital", "TunerSettings", "DisplaySettings", "SystemSettings", "PerformanceSettings", "PowerSettings"}, "Conjunto de ecrãs inválido")
    settings = project.get("pedalboard", {})
    require(isinstance(settings, dict), "Configuração da pedalboard inválida")
    integer(settings.get("holdMs", 600), 250, 2000, "Toque prolongado")
    integer(settings.get("budgetKiB", 150), 1, 1024, "Orçamento gráfico")
    tuner = project.get("tuner", {})
    require(isinstance(tuner, dict), "Configuração do afinador inválida")
    integer(tuner.get("strobeRate", 100), 25, 200, "Velocidade Strobe")
    require(isinstance(assets, dict) and len(assets) <= 128, "Máximo de 128 recursos")
    images = {}
    pixels_total = 0
    for id, asset in assets.items():
        require(re.fullmatch(r"[a-f0-9]{64}", id) and isinstance(asset, dict), "ID de recurso inválido")
        require(isinstance(asset.get("name"), str) and len(asset["name"]) <= 255, "Nome de recurso inválido")
        image = image_from(decode(asset.get("png")), ["PNG"])
        require(image.size == (asset.get("w"), asset.get("h")), "Dimensões de recurso inválidas")
        pixels_total += image.width * image.height
        require(pixels_total <= 4 * MAX_PIXELS, "Limite total de píxeis de origem excedido")
        images[id] = image
    for page, elements in screens.items():
        require(isinstance(elements, list) and len(elements) <= 160, f"{page}: máximo de 160 camadas")
        ids = set()
        for e in elements:
            require(isinstance(e, dict) and e.keys() <= ELEMENT_KEYS, f"{page}: propriedade desconhecida")
            id = e.get("id")
            require(isinstance(id, str) and ID.fullmatch(id) and id not in ids, f"{page}: ID inválido ou duplicado")
            ids.add(id)
            kind = choice(e.get("type"), CONTRACT["types"], id)
            rectangle([e.get(k) for k in ("x", "y", "w", "h")], WIDTH, HEIGHT, id)
            if "touch" in e:
                require(page != "Calibrate", "A calibração usa alvos visuais")
                rectangle(e["touch"], WIDTH, HEIGHT, id)
            for key in ("visible", "locked", "maskTint", "dim", "footswitch", "triangles"):
                if key in e:
                    require(isinstance(e[key], bool), f"{id}: {key} deve ser booleano")
            for key in COLORS + ("key", "yellowColor", "purpleColor", "successColor", "errorColor"):
                if key in e:
                    require(isinstance(e[key], str) and COLOR.fullmatch(e[key]), f"{id}: cor inválida")
            for key, default, values in (
                ("align", "left", ["left", "center", "right"]),
                ("valign", "top", ["top", "center", "bottom"]),
                ("font", "Classic", CONTRACT["fonts"]),
                ("variant", "row", ["row", "compact"]),
                ("format", "rgb565", CONTRACT["formats"]),
                ("transparency", "mask", ["mask", "key", "none"]),
            ):
                choice(e.get(key, default), values, id)
            integer(e.get("radius", 0), 0, 120, id)
            integer(e.get("size", 1), 1, 4, id)
            text = e.get("text", "")
            require(isinstance(text, str) and len(text) <= 128 and text.isprintable() or text == "",
                    f"{id}: texto de uma linha, até 128 caracteres")
            if text:
                text.encode("utf-8")
            index = integer(e.get("index", 0), 0, 15, id)
            if kind == "Presets":
                integer(index, 0, 4, id)
            if kind == "Chain":
                integer(index, 0, 6, id)
            for key in BINDINGS:
                if key in e:
                    kind = choice(e[key], CONTRACT["bindings"], id)
                    limit = CONTRACT["bindings"][kind]
                    if limit > 1:
                        integer(index, 0, limit - 1, id)
            for key, arg_key in (("action", "arg"), ("longAction", "longArg")):
                if key in e:
                    action = choice(e[key], CONTRACT["actions"], id)
                    arg = integer(e.get(arg_key, 0), 0, 39, id)
                    require(arg in CONTRACT["actions"][action].get(page, []), f"{id}: ação incompatível com o ecrã")
            integer(e.get("pulseMs", 0), 0, 10000, id)
            for key, low, high, default in (("stroke",1,12,3),("segments",4,64,32),("gap",1,95,32),("scale",10,100,50)):
                integer(e.get(key, default),low,high,id)
            minimum = integer(e.get("pulseMin", 25), 0, 100, id)
            integer(e.get("pulseMax", 100), minimum, 100, id)
            variants = e.get("variants", {})
            require(isinstance(variants, dict) and len(variants) <= 64, f"{id}: variantes inválidas")
            for variant, asset in variants.items():
                require(ID.fullmatch(variant) and asset in assets, f"{id}: variante inválida")
            if e["type"] in ("Icon", "Image") and e.get("asset"):
                choice(e["asset"], assets, id)
                image = images[e["asset"]]
                if "crop" in e:
                    rectangle(e["crop"], image.width, image.height, id)
        if page == "Performance":
            controls = []
            for e in elements:
                if e.get("visible", True) and (e.get("action") or e.get("longAction")) and e.get("action") != "preset.header_swipe":
                    x, y, w, h = e.get("touch", [e[k] for k in ("x", "y", "w", "h")])
                    for ox, oy, ow, oh, other in controls:
                        require(not (x < ox+ow and ox < x+w and y < oy+oh and oy < y+h),
                                f"{e['id']}: área de toque sobrepõe {other}")
                    controls.append((x, y, w, h, e["id"]))
    targets = {e["id"]: e for e in screens["Calibrate"]}
    for index in range(4):
        x, y = (295 if index & 1 else 24), (214 if index & 2 else 59)
        for suffix, rect in (("h", [x - 8, y, 17, 1]), ("v", [x, y - 8, 1, 17])):
            target = targets.get(f"cross-{index}-{suffix}", {})
            require([target.get(k) for k in ("x", "y", "w", "h")] == rect
                    and target.get("condition") == "view.calibration_step"
                    and target.get("index", 0) == index and target.get("visible", True)
                    and not target.get("unless") and target.get("locked") is True
                    and target.get("type") == "Rectangle" and "bg" in target,
                    "Os quatro alvos da calibração têm de manter as posições físicas e estar visíveis")
    return images


def cpp_string(value):
    # Fixed-width octal escapes keep non-ASCII and control bytes out of C++ tokens.
    return '"' + "".join(chr(c) if 32 <= c < 127 and c not in (34, 63, 92) else f"\\{c:03o}"
                         for c in value.encode()) + '"'


def symbol(value):
    return "".join(part[0].upper() + part[1:] for part in re.split(r"[._]", value)) if value else "None"


def build_output(project, clip_previews=False, resource_limit=None):
    images = validate(project)
    unique, definitions, rows, stats, preview_cache = {}, [], {}, {}, {}
    total_asset_bytes = 0
    settings = project.get("pedalboard", {})
    budget = settings.get("budgetKiB", 150) * 1024
    if resource_limit is not None:
        budget = min(resource_limit, budget)

    def packed_asset(source, element):
        nonlocal total_asset_bytes
        info, preview = encode_image(images[source], element)
        w, h, bits, key, color_key, data, palette, mask = info
        size = len(data) + 2 * len(palette) + len(mask)
        if info not in unique:
            id = unique[info] = len(unique)
            total_asset_bytes += size
            require(total_asset_bytes <= budget, f"Os recursos gráficos excedem o orçamento de {budget} bytes")
            for name, values, c_type in (("pixels", data, "uint8_t"), ("pal", palette, "uint16_t"), ("mask", mask, "uint8_t")):
                if values:
                    lines = ["    " + ", ".join(map(str, values[i:i+24])) for i in range(0, len(values), 24)]
                    definitions.append(f"const {c_type} {name}{id}[] PROGMEM = {{\n" + ",\n".join(lines) + "\n};")
            definitions.append(f"const Asset asset{id} PROGMEM = " +
                               f"{{{w}, {h}, {bits}, {key}, {str(color_key).lower()}, pixels{id}, " +
                               (f"pal{id}, " if palette else "nullptr, ") +
                               (f"mask{id}" if mask else "nullptr") + "};")
            if clip_previews:
                preview_cache[str(id)] = png(preview)
        id = unique[info]
        return f"&asset{id}", {"name": project["assets"][source]["name"], "width": w, "height": h,
                               "bits": bits, "bytes": size, "resource": str(id)}

    for page in CONTRACT["screens"]:
        rows[page] = []
        stats[page] = {}
        for e in project["screens"].get(page, []):
            if not e.get("visible", True):
                continue
            asset_pointer = "nullptr"
            variants_pointer = "nullptr"
            variant_count = 0
            if e["type"] in ("Icon", "Image"):
                estimates, variants = {}, []
                if e.get("asset"):
                    asset_pointer, estimates = packed_asset(e["asset"], e)
                for key, source in e.get("variants", {}).items():
                    pointer, estimate = packed_asset(source, {k: v for k, v in e.items() if k != "crop"})
                    variants.append("{" + cpp_string(key) + ", " + pointer + "}")
                    estimates.setdefault("variants", {})[key] = estimate
                if estimates:
                    stats[page][e["id"]] = estimates
                if variants:
                    name = f"variants{page}{len(rows[page])}"
                    definitions.append(f"const AssetVariant {name}[] PROGMEM = {{" + ", ".join(variants) + "};")
                    variants_pointer, variant_count = name, len(variants)
            rect = "{" + ", ".join(str(e[k]) for k in ("x", "y", "w", "h")) + "}"
            touch = "{" + ", ".join(map(str, e.get("touch", [0, 0, 0, 0]))) + "}"
            colors = "{{" + "}, {".join(", ".join(str(rgb565(e[k])) if k in e else "Unset"
                                          for k in COLORS[i:i+3]) for i in range(0, len(COLORS), 3)) + "}}"
            bindings = ", ".join("Binding::" + symbol(e.get(k)) for k in BINDINGS)
            options = [rect, touch, e["type"], "Font::" + e.get("font", "Classic"), colors, bindings,
                       "Action::" + symbol(e.get("action")), str(e.get("index", 0)), str(e.get("arg", 0)),
                       str(e.get("size", 1)), str(e.get("radius", 0)),
                       str(["left", "center", "right"].index(e.get("align", "left"))),
                       str(["top", "center", "bottom"].index(e.get("valign", "top"))),
                       str(e.get("variant") == "compact").lower(), cpp_string(e.get("text", "")), asset_pointer]
            options += [variants_pointer, str(variant_count), "Action::" + symbol(e.get("longAction")),
                        str(e.get("longArg", 0)), str(e.get("pulseMs", 0)), str(e.get("pulseMin", 25)),
                        str(e.get("pulseMax", 100))]
            options += [str(rgb565(e[k])) if k in e else default for k, default in
                        (("yellowColor", "0xe668"), ("purpleColor", "0xa2fb"),
                         ("successColor", "0x8672"), ("errorColor", "0xb945"))]
            options += [str(e.get(k, False)).lower() for k in ("maskTint", "dim", "footswitch")]
            options += [str(e.get(k, default)) for k, default in (("stroke",3),("segments",32),("gap",32),("scale",50))]
            options += [str(e.get("triangles", True)).lower()]
            options[2] = "Kind::" + options[2]
            rows[page].append("    {" + ", ".join(options) + "}")
    enums = [
        f"enum class {name} : uint8_t {{ None, " + ", ".join(map(symbol, CONTRACT[category])) + " };"
        for name, category in (("Action", "actions"), ("Binding", "bindings"), ("Kind", "types"), ("Font", "fonts"))
    ]
    content = ["// Generated by designer/compiler.py. Edit the project JSON instead.", "#pragma once",
               '#include "DesignerTypes.h"', "namespace panel { namespace ui {", *enums, f'constexpr uint16_t HoldMs = {settings.get("holdMs", 600)};',
               f'constexpr uint16_t StrobeRate = {project.get("tuner", {}).get("strobeRate", 100)};', "#ifdef NEO_DESIGNER_LAYOUT_DATA"]
    content += definitions
    for page, elements in rows.items():
        if elements:
            content += [f"const Element layout{page}[] PROGMEM = {{", ",\n".join(elements), "};"]
    for index, page in enumerate(rows):
        content.append(f'static_assert(unsigned(Page::{page}) == {index}, "Layout order must match panel::Page");')
    content.append("const Layout layouts[] PROGMEM = {")
    for page, elements in rows.items():
        content.append(f"    {{layout{page}, {len(elements)}}}," if elements else "    {nullptr, 0},")
    content += ["};", "#endif", "} }", ""]
    return "\n".join(content), {"bytes": total_asset_bytes, "budget": budget, "assets": stats, "previews": preview_cache}


def partition_size(filename):
    entries = Path(filename).read_bytes()
    sizes = [size for magic, kind, _, _, size in struct.iter_unpack("<HBBII20x", entries)
             if magic == 0x50AA and kind == 0]
    require(bool(sizes), "Tabela sem partição de aplicação")
    return min(sizes)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--asset-report", action="store_true", help="Print unique image sizes instead of the C++ layout")
    args = parser.parse_args()
    header, report = build_output(json.loads((HERE / "default.json").read_text()))
    if args.asset_report:
        unique = {}
        for layers in report["assets"].values():
            for asset in layers.values():
                for resource in [asset, *asset.get("variants", {}).values()]:
                    if "resource" in resource:
                        unique[resource["resource"]] = {k: v for k, v in resource.items() if k != "variants"}
        print(json.dumps({"bytes": report["bytes"], "budget": report["budget"],
                          "assets": list(unique.values())}, indent=2))
    else:
        print(header, end="")
