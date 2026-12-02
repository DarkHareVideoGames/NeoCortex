"""Install the unified interface in the canonical NeoCortex layout."""
import json
from pathlib import Path

HERE = Path(__file__).resolve().parent
BG, INK, SOFT, RULE, PANEL = "#030303", "#DEDEDE", "#888888", "#383838", "#202020"
RED, GREEN, GOLD, PURPLE = "#BE2828", "#80CC90", "#E8CC42", "#A35DDB"


def layer(id, kind, rect, **attributes):
    return dict(id=id, type=kind, **dict(zip(("x", "y", "w", "h"), rect)), **attributes)


def label(id, rect, text="", **options):
    return layer(id, "Dynamic" if options.get("binding") else "Text", rect,
                 text=text, color=options.pop("color", INK), font=options.pop("font","Barlow14"),
                 valign=options.pop("valign","center"), **options)


def button(id, rect, text="", action="screen.navigate", arg=2, **options):
    return layer(id, "Button", rect, text=text, color=options.pop("color", INK),
                 bg=options.pop("bg", PANEL), border=RULE, font=options.pop("font","Barlow14"),
                 align="center", valign=options.pop("valign","center"), action=action, arg=arg, radius=4, **options)


def install_parameter_editor(project):
    from PIL import Image, ImageDraw
    from io import BytesIO
    from hashlib import sha256
    from base64 import b64encode

    image = Image.new("RGBA", (64, 64))
    draw = ImageDraw.Draw(image)
    draw.arc((12, 12, 53, 53), 218, 530, fill="white", width=6)
    draw.polygon([(9, 12), (9, 33), (29, 33)], fill="white")
    stream = BytesIO()
    image.save(stream, format="PNG")
    raw = stream.getvalue()
    revert = sha256(raw).hexdigest()
    project["assets"][revert] = dict(name="icons-revert", png=b64encode(raw).decode(), w=64, h=64)
    assets = {asset["name"]: key for key, asset in project["assets"].items()}

    def icon(id, x, asset, action, **style):
        return layer(id, "Icon", (x+10,5,20,20), asset=asset, format="mono",
                     maskTint=True, touch=[x,0,40,32], action=action, arg=0, **style)

    elements = [
        layer("header", "Rectangle", (0,0,320,32), bg=PANEL),
        icon("editor-back", 2, assets["icons-back"], "parameter.back", color=INK),
        label("title", (49,0,135,32), "EDITOR", color=SOFT),
        icon("editor-revert", 232, revert, "parameter.revert", color=INK),
        icon("editor-save", 278, assets["icons-save"], "parameter.save",
             binding="project.save_icon", color="#D6A34D", inactiveColor="#888888",
             pulseMs=1800, pulseMin=25, pulseMax=100),
        label("editor-title", (10,34,252,22), binding="view.heading"),
        label("slot", (265,34,45,22), binding="effect.editor.slot", align="right", color=SOFT),
    ]
    for i in range(6):
        x, y = 5 + i % 3 * 105, 57 + i // 3 * 74
        common = dict(index=i, align="center")
        elements += [
            layer(f"parameter-panel-{i}", "Rectangle", (x,y,100,71),
                  condition="effect.parameter.present", index=i, bg=PANEL, border=RULE, radius=5),
            label(f"parameter-name-{i}", (x+2,y,96,18), binding="effect.parameter.name",
                  condition="effect.parameter.present", **common),
            layer(f"knob-{i}", "RotaryKnob", (x+32,y+18,36,36), index=i,
                  binding="effect.parameter.position", condition="effect.parameter.rotary",
                  color=INK, bg="#393939", border="#888888",
                  action="parameter.adjust", arg=i, touch=[x,y,100,71]),
            layer(f"choice-{i}", "ParameterControl", (x+9,y+19,82,33), index=i,
                  binding="effect.parameter.boolean", condition="effect.parameter.choice",
                  color=INK, bg="#353535", border="#888888",
                  action="parameter.step", arg=i, touch=[x,y,100,71]),
            label(f"parameter-value-{i}", (x+2,y+52,96,19), binding="effect.parameter.value",
                  font="Barlow18", condition="effect.parameter.present", **common),
        ]
    elements += [
        button("editor-select", (6,208,82,29), "SELECT", action="effect.select", arg=0),
        button("editor-bypass", (94,208,60,29), "BYPASS", action="effect.editor.toggle", arg=0,
               binding="effect.editor.active", activeColor=GREEN),
        label("editor-message", (160,206,81,32), binding="view.message", color=SOFT),
        button("editor-more", (246,208,68,29), "MORE", action="parameter.more", arg=0,
               condition="effect.parameter.more"),
    ]
    project["screens"]["Parameters"] = elements


def install(project):
    project["unified"] = 1
    project.setdefault("tuner", {"strobeRate": 100})
    screens = project["screens"]
    assets = {asset["name"]: key for key, asset in project["assets"].items()}
    old = {e["id"]:e for e in screens["Performance"]}
    for e in screens["Performance"]:
        if e["id"] in {"preset-number","preset-name","brand-neo","brand-cortex","link-status","link-icon","footswitch"}:
            continue
        if e["id"].endswith("-name") and e.get("binding") == "effect.caption":
            e["w"] = 48
            e["x"] += 4
        if e.get("color","").lower() == "#777777":
            e["color"] = SOFT
    old["preset-number"].update(x=8,y=0,w=48,h=36,font="Rajdhani32",touch=[0,0,55,37])
    old["preset-name"].update(x=57,y=1,w=154,h=34,font="Barlow18",touch=[55,0,156,37])
    old["brand-neo"].update(x=211,y=0,w=34,h=20,text="NEO",color=INK,size=1,font="Barlow18",
                            touch=[211,0,34,20])
    screens["Performance"].remove(old["brand-cortex"])
    screens["Performance"].append(label("brand-cortex",(244,0,68,20),"CORTEX",color=RED,
        font="Barlow18",touch=[245,0,68,20],action="screen.navigate",arg=6,
        longAction="screen.navigate",longArg=2))
    old["link-status"].update(x=259,y=22,w=51,h=13,font="Classic",touch=[259,20,54,18],align="right")
    old["link-icon"].update(type="Led",x=313,y=26,w=4,h=4,binding="bluetooth.connected")
    for key in ("asset","tint","maskTint"): old["link-icon"].pop(key,None)
    old["footswitch"].update(w=82,font="Barlow14")
    for key,index in (("amplifier",2),("cabinet",3)):
        old[key].update(binding="effect.active",index=index,dim=True,
                         action="effect.toggle",arg=index,
                         longAction="effect.edit",longArg=index)
    screens["Performance"] = [e for e in screens["Performance"] if e["id"] not in {
        "cap-pedal","cap-led","cap-slot","cap-name",
        "cab-pedal","cab-led","cab-slot","cab-name",
    }]
    screens["Performance"].append(layer("amp-switch","Led",(125,94,5,5),
        binding="effect.active",index=2,color="#17191B",activeColor="#80CC90"))
    screens["Performance"].append(layer("cabinet-switch","Led",(203,84,5,5),
        binding="effect.active",index=3,color="#17191B",activeColor="#80CC90"))
    screens["Performance"].append(layer("settings-gear","Icon",(207,22,15,15),asset=assets["icons-settings-neo"],
            color=INK,maskTint=True,format="mono",action="screen.navigate",arg=2,touch=[211,20,16,18]))
    screens["Performance"] = [e for e in screens["Performance"] if e["id"] != "stage-lock"]
    screens["Performance"].append(layer("stage-lock","Icon",(230,24,11,11),asset=assets["icons-lock"],
            color=SOFT,activeColor="#D6A34D",maskTint=True,format="mono",binding="view.locked",
            touch=[228,20,15,18],longAction="settings.lock",longArg=0))
    screens["Performance"].append(layer("performance-save","Icon",(249,22,15,15),asset=assets["icons-save"],
            color="#D6A34D",maskTint=True,format="mono",binding="project.save_icon",
            condition="project.save_visible",pulseMs=1800,pulseMin=25,pulseMax=100,
            action="screen.navigate",arg=5,touch=[247,20,12,18]))

    def header(title, target=4):
        return [
            layer("header", "Rectangle", (0,0,320,38), bg=PANEL),
            label("title",(11,0,204,36),title,font="Barlow18"),
            label("brand",(224,1,86,35),"NEOCORTEX",color=RED,align="right"),
            layer("rule", "Rectangle", (0,37,320,1), bg=RED),
        ]

    def nav(id, rect, text, arg):
        return button(id,rect,text,arg=arg)

    screens["Settings"] = header("SETTINGS")
    for i,(text,arg) in enumerate((("BLUETOOTH",3),("FOOTSWITCHES",8),("PRESETS",0),("DISPLAY",10),
                                    ("TOUCH",12),("TUNER",9),("PERFORMANCE",13),("POWER",14),("SYSTEM",11))):
        screens["Settings"].append(nav(text.lower(),(9+(i%3)*102,52+(i//3)*46,98,38),text,arg))
    screens["Settings"].append(nav("back",(9,205,80,28),"BACK",4))

    screens["DisplaySettings"] = header("DISPLAY") + [
        label("brightness-label",(12,65,110,23),"BRIGHTNESS"),
        layer("brightness", "Slider", (72,110,231,18), color=RED,bg=RULE,
              binding="view.brightness",touch=[72,95,231,45],action="settings.brightness"),
        nav("back",(9,205,81,28),"BACK",2),
    ]
    screens["SystemSettings"] = header("SYSTEM") + [
        label("system-info",(10,65,300,30),binding="system.status"),
        nav("back",(9,205,81,28),"BACK",2),
    ]
    screens["PerformanceSettings"] = header("PERFORMANCE") + [
        button("lock",(10,59,145,37),binding="view.locked", action="settings.lock",arg=0,
               longAction="settings.lock",longArg=0),
        label("lock-info",(10,105,300,30),"Toca para bloquear; mantém ~0,6 s para desbloquear.",color=SOFT),
        nav("back",(9,205,81,28),"BACK",2),
    ]
    screens["PowerSettings"] = header("POWER") + [
        button("sleep",(10,59,145,37),"DISPLAY OFF",action="settings.power",arg=0),
        label("resume-info",(10,105,300,30),"Toca no ecrã para voltar a acender.",color=SOFT),
        nav("back",(9,205,81,28),"BACK",2),
    ]

    screens["Footswitches"] = header("FOOTSWITCHES") + [
        label("mode",(11,40,296,22),binding="footswitch.mode",color=SOFT)
    ]
    for i in range(4):
        x,y = 9+152*(i//2), 66+62*(i%2)
        color = PURPLE if i % 2 else GOLD
        screens["Footswitches"] += [
            button(f"switch-{i}",(x,y,149,58),action="footswitch.choose",arg=i,index=i,enabled="footswitch.enabled"),
            layer(f"switch-color-{i}","Rectangle",(x+1,y+4,3,50),bg=color),
            label(f"switch-label-{i}",(x+10,y+3,64,18),binding="footswitch.label",index=i,color=color),
            label(f"switch-number-{i}",(x+71,y+2,37,24),binding="footswitch.number",index=i,font="Rajdhani32",valign="top"),
            label(f"switch-active-{i}",(x+109,y+4,36,16),"ATIVO",index=i,condition="footswitch.active",color=GREEN),
            label(f"switch-name-{i}",(x+10,y+31,119,19),binding="footswitch.name",index=i),
            label(f"switch-edit-{i}",(x+130,y+30,14,19),">",color=color,index=i,condition="footswitch.enabled"),
        ]
    screens["Footswitches"] += [
        label("message",(97,198,215,35),binding="view.message",color=SOFT),
        nav("back",(9,205,80,28),"BACK",2),
    ]
    for i,e in enumerate(x for x in screens["Browser"] if x["type"]=="Presets"):
        screens["Browser"].append(label(f"assignments-{i}",(188,e["y"],116,e["h"]),binding="preset.list.assignments",
            index=i,color=GOLD,align="right",font="Classic"))
    screens["Browser"].append(label("assign-target",(165,42,144,16),binding="footswitch.label",index=0,align="right").copy())
    screens["Browser"][-1].update(binding="footswitch.target")

    for page,mode,kind in (("Tuner","NEEDLE","Needle"),("TunerStrobe","STROBE","Strobe"),("TunerDigital","DIGITAL","Arc")):
        strobe = kind == "Strobe"
        digital = kind == "Arc"
        visual = (88,28,144,144) if strobe else (77,28,166,64) if digital else (20,40,280,39)
        note = (101,55,118,92) if strobe else (105,92,110,67) if digital else (50,83,220,95)
        screens[page] = [
            layer("black","Rectangle",(0,0,320,240),bg=BG),
            label("title",(12,2,130,27),"TUNER",color=SOFT,font="Barlow18"),
            label("brand",(202,2,107,27),"NEOCORTEX",align="right",color=RED,
                  action="screen.navigate",arg=9,touch=[199,0,121,29]),
            layer("mode-rule","Rectangle",(12,29,60,1),bg=RED),
            label("mode",(12,32 if strobe else 9,76,15),mode,color=SOFT,font="Barlow14") if strobe else
                label("mode",(68,4,116,23),mode,color=SOFT),
            layer("meter",kind,visual,color=RED,activeColor=GREEN,border=RULE,stroke=4 if strobe else 3,
                  segments=24 if strobe else 10,gap=25,scale=50,triangles=True,binding="tuner.valid"),
            (layer("note","Digits",note,binding="tuner.note",color=INK,stroke=5) if digital else
             label("note",note,binding="tuner.note",font="Rajdhani86" if strobe else "Rajdhani110",align="center")),
            label("cents",(74,169 if strobe or digital else 173,172,40),binding="tuner.cents",color=RED,activeColor=GREEN,
                  font="Rajdhani32",align="center",index=0,condition="tuner.shows"),
            label("direction",(101,211,118,23),binding="tuner.state",color=RED,activeColor=GREEN,font="Barlow18",align="center",
                  index=3,condition="tuner.shows"),
            label("mute",(12,211,78,23),binding="tuner.muted",color=SOFT,index=2,condition="tuner.shows",
                  action="tuner.mute"),
            label("reference",(232,211,75,23),binding="tuner.frequency",align="right",color=SOFT,index=1,
                  condition="tuner.shows",action="tuner.reference"),
        ]
        if not strobe and not digital:
            for i,(x,txt) in enumerate([(19,"-50"),(143,"0"),(271,"+50")]):
                screens[page].append(label(f"scale-{i}",(x,76,30,12),txt,color=SOFT,align="center"))
    screens["TunerSettings"] = header("TUNER SETTINGS")
    for i,(text,kind) in enumerate((("NEEDLE","Needle"),("STROBE","Strobe"),("DIGITAL","Arc"))):
        x = 10 + i*101
        screens["TunerSettings"] += [
            button(f"mode-{i}",(x,44,96,44),text,action="tuner.option",arg=i,index=i,
                   tint="tuner.mode",activeColor=GREEN,activeBg="#26332A",valign="bottom"),
            layer(f"preview-{i}",kind,(x+39,49,18,14),color=SOFT,border=SOFT,segments=8,stroke=1,
                  triangles=False),
        ]
    for i in range(3,16):
        row,col = divmod(i-3,3)
        screens["TunerSettings"].append(button(f"tune-option-{i}",(10+col*101,94+row*24,96,23),
                                              action="tuner.option",arg=i,index=i,binding="tuner.pref"))
    screens["TunerSettings"].append(nav("back",(215,215,94,19),"BACK",2))
    screens["TunerSettings"].append(nav("preview-back",(112,215,94,19),"TUNER / PLAY",4))

    install_parameter_editor(project)
    return project


if __name__ == "__main__":
    path = HERE / "default.json"
    project = json.loads(path.read_text())
    if not project.get("unified"):
        path.write_text(json.dumps(install(project),ensure_ascii=False,indent=2)+"\n")
