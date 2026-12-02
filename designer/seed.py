"""Recreates the original NeoCortex screen geometry as editable layers."""
import json
from pathlib import Path

HERE = Path(__file__).resolve().parent
contract = json.loads((HERE / "contract.json").read_text())
project = {"version": 1, "grid": {"size": 8, "visible": False, "snap": False},
           "assets": {}, "screens": {name: [] for name in contract["screens"]}}

BG, PANEL, RED, QUIET, RULE, WHITE, GREEN, AMBER = (
    "#080808", "#202020", "#BE2828", "#777777", "#353535", "#DEDEDE", "#80CC90", "#C99547"
)


def add(id, type, rect, **options):
    x, y, w, h = rect
    elements.append(dict(id=id, type=type, x=x, y=y, w=w, h=h, **options))


def box(id, rect, bg=PANEL, **options):
    add(id, "Rectangle", rect, bg=bg, **options)


def label(id, value, rect, color=WHITE, **options):
    add(id, "Dynamic" if options.get("binding") else "Text", rect, text=value, color=color, **options)


def button(id, value, rect, action, arg=0, **options):
    add(id, "Button", rect, text=value, bg=PANEL, border=RULE, align="center", valign="center",
        action=action, arg=arg, **options)


def footer(col, value, action, arg=0, **options):
    button(f"footer-{col + 1}", value, (8 + 77 * col, 204, 73, 31), action, arg, **options)


def header(title):
    box("top-bar", (0, 0, 320, 36), action="screen.navigate", arg=2)
    label("brand-neo", "NEO", (10, 10, 36, 16), RED, size=2)
    label("brand-cortex", "CORTEX", (46, 10, 76, 16), size=2)
    label("stage-lock", "LOCK", (148, 15, 30, 8), AMBER, condition="view.locked", align="right")
    label("link-status", "", (181, 15, 114, 8), QUIET, align="right", binding="bluetooth.status")
    add("link-led", "Led", (305, 15, 7, 7), color=QUIET, activeColor=GREEN, binding="bluetooth.connected")
    box("top-rule", (0, 36, 320, 1), RULE)
    if title:
        label("screen-title", title, (10, 48, 275, 8), QUIET)
    label("modified", "MODIFIED", (250, 48, 60, 8), AMBER, align="right", condition="project.modified")


for name in project["screens"]:
    elements = project["screens"][name]
    titles = dict(Performance="PERFORMANCE", Tuner="AFINADOR", Browser="PRESET BROWSER",
                  Signal="SIGNAL CHAIN", Parameters="PARAMETER EDITOR", Save="SAVE PRESET",
                  Settings="SETTINGS", Name="NOME DO PRESET", Bluetooth="BLUETOOTH",
                  Alias="NOME LOCAL DO DISPOSITIVO")
    header(titles.get(name))
    if name == "Performance":
        box("preset-card", (9, 64, 302, 70), touch=[0, 57, 320, 85], action="screen.navigate", arg=0)
        label("preset-name", "", (19, 76, 255, 32), binding="preset.name", font="Sans12",
              valign="center", condition="preset.named")
        label("preset-unavailable", "Nome indisponivel", (19, 84, 220, 8), QUIET,
              condition="preset.known", unless="preset.named")
        label("preset-waiting", "A aguardar o preset", (19, 84, 220, 8), QUIET, unless="preset.known")
        label("preset-number", "", (244, 69, 58, 56), RED, binding="preset.number", font="Sans24",
              align="right", valign="center")
        label("cap-bank", "", (19, 119, 176, 8), QUIET, binding="preset.bank")
        for i in range(7):
            add(f"slot-{i+1}", "Chain", (9 + 43 * i, 146, 41, 40), bg=PANEL, color=WHITE,
                inactiveColor=QUIET, activeColor=RED, border=RULE, index=i, variant="compact")
        footer(0, "PREV", "preset.previous", enabled="preset.ready")
        footer(1, "NEXT", "preset.next", enabled="preset.ready")
        footer(2, "EDIT", "screen.navigate", 1)
        footer(3, "TUNER", "tuner.open", enabled="view.unlocked")
    elif name == "Tuner":
        style = dict(binding="tuner.centered", inactiveColor=QUIET, activeColor=GREEN)
        label("note", "", (50, 57, 220, 64), RED, binding="tuner.note", font="Sans18", size=2,
              align="center", valign="center", tint="tuner.centered", inactiveColor=QUIET, activeColor=GREEN)
        label("cents", "", (46, 123, 228, 18), RED, binding="tuner.cents", size=2,
              align="center", valign="center", tint="tuner.centered", inactiveColor=QUIET, activeColor=GREEN)
        add("meter", "Meter", (14, 147, 292, 37), color=RED, border=RULE, **style)
        for id, value, rect, align in (("low", "-50", (20, 187, 30, 8), "left"),
                ("mid", "0", (140, 187, 40, 8), "center"), ("high", "+50", (270, 187, 30, 8), "right")):
            label(id, value, rect, QUIET, align=align)
        footer(0, "EXIT", "tuner.close", enabled="view.unlocked")
        footer(1, "", "tuner.reference", binding="tuner.frequency", enabled="view.unlocked")
        footer(2, "", "tuner.mute", binding="tuner.muted", enabled="view.unlocked")
    elif name == "Browser":
        add("swipe-area", "Rectangle", (0, 59, 320, 142), action="preset.swipe")
        for i in range(5):
            add(f"preset-row-{i+1}", "Presets", (10, 66 + 27*i, 300, 25), bg=PANEL, color=WHITE,
                inactiveColor=QUIET, activeColor=RED, border=RULE, index=i, action="preset.choose", arg=i)
        footer(0, "BACK", "preset.back")
        footer(1, "UP", "preset.scroll")
        footer(2, "DOWN", "preset.scroll", 1)
    elif name == "Signal":
        for i in range(7):
            add(f"effect-row-{i+1}", "Chain", (10, 64 + 19*i, 300, 18), bg=PANEL, color=WHITE,
                inactiveColor=QUIET, activeColor=RED, border=RULE, index=i, action="effect.toggle", arg=i)
        footer(0, "BACK", "screen.navigate", 4)
        footer(3, "SAVE", "screen.navigate", 5, enabled="view.unlocked")
    elif name == "Parameters":
        label("effect-name", "", (10, 67, 300, 18), binding="view.heading", size=2)
        for i in range(3):
            y = 93 + 35*i
            box(f"parameter-bg-{i+1}", (10, y, 300, 33))
            label(f"parameter-label-{i+1}", "", (15, y+4, 194, 13), binding="effect.parameter.name", index=i)
            label(f"parameter-value-{i+1}", "", (215, y+4, 88, 8), binding="effect.parameter.value", index=i, align="right")
            add(f"parameter-slider-{i+1}", "Slider", (15, y+19, 290, 7), color=RED, bg=RULE,
                binding="effect.parameter.position", index=i, condition="effect.parameter.present",
                action="parameter.adjust", arg=i, touch=[0, y+13, 320, 22])
        footer(0, "BACK", "parameter.back")
        footer(1, "CANCEL", "parameter.revert", enabled="view.unlocked")
        footer(2, "MORE", "parameter.more", condition="effect.parameter.more")
        footer(3, "SAVE", "parameter.save", enabled="view.unlocked")
    elif name in ("Save", "Confirm"):
        if name == "Confirm":
            label("confirm-title", "", (10, 48, 240, 8), QUIET, binding="view.confirm_title")
        label("preset-heading", "", (10, 77, 300, 17), binding="view.heading", size=2)
        label("operation-message", "", (10, 114, 300, 16), QUIET,
              binding="view.message", tint="project.modified", activeColor=AMBER)
        if name == "Confirm":
            label("pending-name", "", (10, 146, 300, 16), binding="view.pending_name")
            footer(0, "CANCEL", "confirm.cancel")
            footer(3, "CONFIRM", "confirm.accept", enabled="view.unlocked")
        else:
            footer(0, "CANCEL", "preset.cancel")
            footer(1, "SAVE", "preset.save", enabled="view.unlocked")
            footer(2, "SAVE AS", "preset.copy", enabled="view.unlocked")
            footer(3, "RENAME", "preset.rename", enabled="view.unlocked")
    elif name == "Settings":
        button("bluetooth", "BLUETOOTH", (10, 67, 146, 34), "screen.navigate", 3)
        button("lock", "", (164, 67, 146, 34), "settings.lock", binding="view.locked",
               tint="view.locked", activeColor=AMBER)
        button("calibrate", "TOUCH CAL", (10, 108, 146, 34), "settings.calibrate")
        button("ble-diag", "BLE DIAG", (164, 108, 146, 34), "settings.diagnostics")
        label("brightness-label", "BRILHO", (10, 155, 55, 8), QUIET)
        add("brightness", "Slider", (72, 152, 231, 13), color=RED, bg=RULE,
            binding="view.brightness", touch=[72, 144, 231, 34], action="settings.brightness")
        label("settings-message", "NeoCortex v0.2", (10, 180, 300, 12), binding="view.message")
        footer(0, "BACK", "screen.navigate", 4)
    elif name == "Bluetooth":
        label("saved-device", "", (10, 58, 300, 9), binding="bluetooth.headline",
              tint="bluetooth.connected", activeColor=GREEN)
        label("bt-message", "", (10, 70, 300, 9), QUIET, binding="bluetooth.message")
        for i in range(3):
            y = 82 + 24*i
            box(f"device-bg-{i+1}", (10, y, 300, 23), condition="bluetooth.row.present",
                index=i, action="bluetooth.select", arg=i)
            box(f"device-mark-{i+1}", (10, y, 3, 23), RULE, condition="bluetooth.row.present", index=i)
            box(f"associated-{i+1}", (10, y, 3, 23), GREEN, condition="bluetooth.row.associated", index=i)
            box(f"selected-{i+1}", (10, y, 3, 23), RED, condition="bluetooth.row.selected", index=i)
            label(f"device-name-{i+1}", "", (17, y+3, 280, 9), binding="bluetooth.row.name", index=i)
            label(f"device-meta-{i+1}", "", (17, y+13, 280, 9), QUIET, binding="bluetooth.row.meta", index=i)
        controls = [("", "scan", {"binding":"bluetooth.scan","enabled":"bluetooth.scan"}),
            ("CONNECT", "connect", {"enabled":"bluetooth.connectable"}),
            ("DISCONNECT", "disconnect", {"enabled":"bluetooth.disconnectable"}),
            ("", "auto", {"binding":"bluetooth.auto", "tint":"bluetooth.auto", "color":QUIET, "activeColor":GREEN}),
            ("", "release", {"binding":"bluetooth.release"}), ("FORGET DEVICE", "forget", {"enabled":"bluetooth.saved"})]
        for i, (value, action, options) in enumerate(controls):
            button(action, value, (10 + 101*(i%3), 155 + 24*(i//3), 98, 22), "bluetooth." + action, **options)
        footer(0, "BACK", "bluetooth.back")
        footer(1, "UP", "bluetooth.scroll")
        footer(2, "DOWN", "bluetooth.scroll", 1)
        footer(3, "ALIAS", "bluetooth.alias", enabled="bluetooth.saved")
    elif name in ("Name", "Alias"):
        box("draft-field", (10, 63, 300, 15))
        label("draft-name", "", (13, 66, 294, 10), binding="view.pending_name")
        for i, key in enumerate("1234567890QWERTYUIOP-ASDFGHJKL ZXCVBNM._"):
            button(f"key-{i}", "_" if key == " " else key, (9+30*(i%10), 84+26*(i//10), 28, 24),
                   "keyboard.key", i)
        label("validation-message", "", (10, 192, 300, 9), AMBER, binding="view.message")
        footer(0, "CANCEL", "keyboard.cancel")
        footer(1, "APAGAR", "keyboard.erase")
        footer(3, "GUARDAR" if name == "Alias" else "CONTINUAR", "keyboard.continue")
    elif name == "Calibrate":
        # These targets can be styled or relocated. Raw conversion depends on the physical corners.
        elements[0].pop("action")
        elements[0].pop("arg")
        label("calibration-help", "Toque nas quatro cruzes", (40, 107, 240, 14), align="center", valign="center")
        for i in range(4):
            x, y = 295 if i & 1 else 24, 214 if i & 2 else 59
            for suffix, rect in (("h", (x-8, y, 17, 1)), ("v", (x, y-8, 1, 17))):
                box(f"cross-{i}-{suffix}", rect, RED, condition="view.calibration_step", index=i, locked=True)

if __name__ == "__main__":
    (HERE / "default.json").write_text(json.dumps(project, indent=2, ensure_ascii=False) + "\n")
