"""Install the editable pedalboard layers in the existing Designer project."""
import hashlib
import json
from pathlib import Path

from PIL import Image

from compiler import png

HERE = Path(__file__).resolve().parent
QUIET, WHITE, GREEN = "#777777", "#DEDEDE", "#80CC90"
RED, PANEL, AMBER = "#BE2828", "#202020", "#D6A34D"


def install(project):
    library = HERE / "assets"
    manifest = json.loads((library / "manifest.json").read_text())
    ids = {}
    for key, entry in manifest["assets"].items():
        raw = (library / entry["source"]).read_bytes()
        uid = ids[key] = hashlib.sha256(raw).hexdigest()
        with Image.open(library / entry["source"]) as image:
            project["assets"].setdefault(uid, dict(name=key, png=png(image), w=image.width, h=image.height))
    project.setdefault("pedalboard", dict(holdMs=600, budgetKiB=150))

    def element(id, kind, rect, **kwargs):
        return dict(id=id, type=kind, **dict(zip(("x", "y", "w", "h"), rect)), **kwargs)

    def label(id, rect, binding=None, **options):
        return element(id, "Dynamic" if binding else "Text", rect,
                       **({"binding": binding} if binding else {}), **options)

    def artwork(id, rect, key, **options):
        return element(id, "Icon" if key.startswith("icons-") else "Image", rect, asset=ids[key], **options)

    def button(id, title, rect, action, arg=0, **options):
        return element(id, "Button", rect, text=title, align="center", valign="center",
                       bg=PANEL, border="#353535", action=action, arg=arg, **options)

    performance = [
        element("top-bar", "Rectangle", (0,0,320,37), bg=PANEL, action="preset.header_swipe"),
        element("top-rule", "Rectangle", (0,37,320,1), bg=RED),
        label("preset-number", (8,2,43,33), "preset.number", font="Sans18", valign="center",
              footswitch=True, yellowColor="#E8CC42", purpleColor="#A35DDB", color=WHITE,
              action="screen.navigate", longAction="screen.navigate", longArg=1, touch=[0,0,52,37]),
        label("preset-name", (57,2,146,33), "preset.name", font="Sans12", valign="center",
              text="A aguardar preset", color=WHITE, longAction="screen.navigate", longArg=7, touch=[52,0,153,37]),
        label("brand-neo", (208,4,36,16), text="NEO", color=RED, size=2,
              action="screen.navigate", arg=6, longAction="screen.navigate", longArg=2, touch=[205,0,115,22]),
        label("brand-cortex", (244,4,75,16), text="CORTEX", color=WHITE, size=2),
        label("link-status", (211,25,90,8), "bluetooth.status", color=QUIET, activeColor=GREEN,
              align="right", longAction="screen.navigate", longArg=3, touch=[205,22,115,15]),
        artwork("link-icon", (304,23,11,11), "icons-bluetooth", format="mono", maskTint=True,
                tint="bluetooth.connected", color=QUIET, activeColor=GREEN),
        label("footswitch", (8,43,56,17), "preset.footswitch", color=QUIET,
              yellowColor="#E8CC42", purpleColor="#A35DDB", footswitch=True, valign="center"),
        artwork("stage-lock", (78,43,15,15), "icons-lock", format="mono", maskTint=True,
                condition="view.locked", color=AMBER),
        artwork("save-indicator", (234,41,20,20), "icons-save", format="mono", maskTint=True,
                binding="project.save_icon", condition="project.save_visible", color=AMBER,
                pulseMs=1800, pulseMin=25, pulseMax=100, successColor=GREEN, errorColor=RED,
                action="screen.navigate", arg=5, enabled="project.save_options", touch=[222,38,44,26]),
        artwork("amplifier", (7,78,125,47), "amps-capture", format="rgb565",
                longAction="effect.edit", longArg=2, touch=[0,65,136,94]),
        label("capture-name", (7,126,126,20), "effect.capture", color=WHITE, align="center", valign="center"),
        artwork("cabinet", (140,65,82,82), "cabinets-4", format="rgb565",
                longAction="effect.edit", longArg=3, touch=[136,65,89,94]),
        label("ir-name", (137,148,88,10), "effect.ir", color=WHITE, align="center", valign="center"),
        element("chain-divider", "Rectangle", (8,160,304,1), bg="#353535"),
    ]

    def pedal(index, prefix, x, y, w, touch, variants=None):
        art = artwork(f"{prefix}-pedal", (x,y,w,72), f"pedals-{prefix if index in (2,3) else 'generic'}",
                      format="indexed8" if variants else "rgb565", binding="effect.art", index=index,
                      dim=True, touch=touch, action="effect.toggle", arg=index, longAction="effect.edit", longArg=index)
        if variants:
            art["variants"] = {name: ids[f"pedals-{name}"] for name in variants}
        performance.extend([
            art,
            element(f"{prefix}-led", "Led", (x+w//2-2,y+22,5,5), binding="effect.active",
                    index=index, color="#17191B", activeColor=GREEN),
            label(f"{prefix}-slot", (x,y+30,w,8), "effect.slot", index=index,
                  align="center", color=WHITE) if index in (2,3) else
            label(f"{prefix}-slot", (x,y+5,w,8), "effect.slot", index=index, align="center", color=WHITE),
            label(f"{prefix}-name", (x-4,y+42,w+8,8), "effect.status" if index in (2,3) else "effect.caption",
                  index=index, align="center", color=WHITE, tint="effect.off", activeColor="#A0A0A0"),
        ])

    pedal(2,"cap",231,69,38,[225,65,47,94])
    pedal(3,"cab",274,69,38,[272,65,48,94])
    for column, (index, tag) in enumerate(((0,"pre1"), (1,"pre2"), (4,"post1"), (5,"post2"), (6,"post3"))):
        # Sharing dimensions allows the compiler to deduplicate the family bitmaps.
        all_families = "gate compressor overdrive distortion fuzz boost eq chorus phaser flanger tremolo delay reverb pitch utility wah filter doubler empty".split()
        pedal(index,tag,10+63*column,165,48,[3+63*column,163,62,77],all_families)
    project["screens"]["Performance"] = performance
    screens = project["screens"]
    header = [e.copy() for e in screens["Settings"][:7]]
    for e in header:
        e.pop("action",None)
        e.pop("arg",None)
    menu = screens["Menu"] = [e.copy() for e in header]
    for i, (title, arg) in enumerate((("PRESETS",0),("SIGNAL CHAIN",1),("SETTINGS",2),
                                      ("BLUETOOTH",3),("PERFORMANCE",4))):
        menu.append(button(f"menu-{arg}", title, (10+154*(i%2),65+44*(i//2),146,34), "screen.navigate",arg))
    screens["Selection"] = [e.copy() for e in header]
    screens["Selection"].append(label("selection-title",(10,47,300,10),"view.heading",color=WHITE))
    screens["Selection"].append(label("selection-message",(10,192,300,8),"view.message",color=QUIET))
    for i in range(5):
        screens["Selection"].append(button(f"option-{i}", "", (10,66+i*26,300,24),"selection.choose",i,
                                                  binding="selection.name",index=i,condition="selection.available"))
    for i,(title,action,arg) in enumerate((("BACK","selection.back",0),
                                          ("UP","selection.scroll",0),("DOWN","selection.scroll",1))):
        screens["Selection"].append(button(f"selection-control-{i}",title,(8+77*i,204,73,31),action,arg))
    screens["Parameters"].append(button("choose-model", "SELECT", (230,60,78,25), "effect.select", enabled="view.unlocked"))
    screens["Parameters"] = [dict(e, w=211) if e["id"] == "effect-name" else e for e in screens["Parameters"]]
    save = [e for e in screens["Save"] if not e["id"].startswith("footer-")]
    for i,(title,action) in enumerate((("CANCEL","cancel"),("SAVE","save"),("SAVE AS","copy"),
                                       ("DISCARD","discard"),("RENAME","rename"))):
        save.append(button(f"save-{action}", title, (10+101*(i%3),148+41*(i//3),97,34),
                           f"preset.{action}", **({"enabled":"view.unlocked"} if i else {}),
                           **({"condition":"project.rename_options"} if action == "rename" else {})))
    for name in ("Save", "Confirm"):
        screens[name].append(artwork("save-indicator", (282,107,20,20), "icons-save", format="mono",
            maskTint=True, binding="project.save_icon", condition="project.save_visible", color=AMBER,
            pulseMs=1800, pulseMin=25, pulseMax=100, successColor=GREEN, errorColor=RED))
    screens["Save"] = [*save, screens["Save"][-1]]
    return project


if __name__ == "__main__":
    path = HERE / "default.json"
    project = json.loads(path.read_text())
    if "pedalboard" in project:
        raise SystemExit("The default project already has a pedalboard.")
    path.write_text(json.dumps(install(project), indent=2, ensure_ascii=False)+"\n")
