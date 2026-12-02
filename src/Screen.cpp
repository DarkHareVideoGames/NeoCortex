#define NEO_DESIGNER_LAYOUT_DATA
#include "generated/DesignerLayout.h"

#include <TFT_eSPI.h>
#include <cstring>
#include <cmath>

namespace panel {
namespace {

using namespace ui;
TFT_eSPI tft;
TFT_eSprite tile(&tft);
constexpr int Width = 320, Height = 240, TileWidth = 80, TileHeight = 24;
constexpr int Columns = Width / TileWidth, Tiles = Columns * (Height / TileHeight);
constexpr uint16_t rgb(unsigned hex) {
    return ((hex >> 8) & 0xf800) | ((hex >> 5) & 0x07e0) | ((hex >> 3) & 0x001f);
}
constexpr uint16_t Background = rgb(0x080808), Quiet = rgb(0x777777);
constexpr uint16_t White = rgb(0xDEDEDE), Rule = rgb(0x353535);
constexpr uint16_t DefaultPanel = rgb(0x202020);
constexpr unsigned BacklightChannel = 7;

#if defined(ST7789_DRIVER)
constexpr char Driver[] = "ST7789";
#else
constexpr char Driver[] = "ILI9341_2";
#endif

constexpr const char* SlotLabels[] = {"PRE1", "PRE2", "CAP", "CAB", "POST1", "POST2", "POST3"};
Page lastPage;
bool firstFrame = true;
uint32_t drawn[Tiles];
bool valid[Tiles];
uint8_t nextTile;
uint8_t hitFlags[MaxLayers];
uint32_t lastPulseFrame;
uint32_t pulseBucket;

// The display fonts contain ASCII. Preserve common musical symbols and
// accents in preset names without passing incomplete UTF-8 to the renderer.
void glyphs(const char* source, char* out, size_t capacity) {
    const auto* cursor = reinterpret_cast<const uint8_t*>(source);
    size_t i = 0;
    while (*cursor && i + 1 < capacity) {
        uint8_t ch = *cursor++;
        if (ch >= 32 && ch < 127) {
            out[i++] = ch;
        } else if (ch == 0xe2 && cursor[0] == 0x99 &&
                   (cursor[1] == 0xaf || cursor[1] == 0xad)) {
            out[i++] = cursor[1] == 0xaf ? '#' : 'b';
            cursor += 2;
        } else if (ch == 0xc3 && *cursor >= 0x80 && *cursor <= 0xbf) {
            constexpr char Fold[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
            out[i++] = Fold[*cursor++ - 0x80];
        } else if ((ch & 0xc0) != 0x80) {
            out[i++] = '?';
        }
    }
    out[i] = 0;
}

struct Value {
    const char* text;
    float number;
    bool active;
    bool present;

    Value(const char* label = "", float position = 0, bool on = false, bool available = true)
        : text(label), number(position), active(on), present(available) {}
};

Value value(Binding id, unsigned i, const View& v, char (&output)[112]) {
    const bool ready = v.connected && !v.locked;
    const auto* bt = v.bluetooth;
    const auto* entry = bt && v.firstDevice + i < bt->count ? &bt->found[v.firstDevice + i] : nullptr;
    switch (id) {
        case Binding::PresetName: return {v.name};
        case Binding::PresetFootswitch:
            return {v.footswitch < 0 ? "" : v.footswitch < 2 ? "FS I" : "FS II"};
        case Binding::ProjectSaveIcon: return {"", 0, v.save != SaveState::Clean};
        case Binding::ProjectSaveVisible: return {"", 0, v.save != SaveState::Clean};
        case Binding::ProjectRenameOptions: return {"", 0, v.saveOptions};
        case Binding::ProjectSaveOptions: return {"", 0, v.save == SaveState::Dirty || v.save == SaveState::Error};
        case Binding::SelectionName: return {v.choices[i] ? v.choices[i] : ""};
        case Binding::SelectionAvailable: return {"", 0, v.choices[i] != nullptr};
        case Binding::EffectCapture: return {v.capture};
        case Binding::EffectIr: return {v.ir};
        case Binding::EffectArt: return {v.slots[i].art, 0, v.slots[i].state == State::On};
        case Binding::EffectCaption:
            return {v.slots[i].state == State::Empty ? "" : v.slots[i].name ? v.slots[i].name : "?"};
        case Binding::PresetNumber:
            if (v.preset < 0) return {"--"};
            snprintf(output, sizeof(output), "%02d", v.preset + 1);
            return {output, float(v.preset + 1), true};
        case Binding::PresetBank:
            if (!v.bank) return {};
            snprintf(output, sizeof(output), "%u", v.bank);
            return {output, float(v.bank), true};
        case Binding::PresetKnown: return {"", 0, v.preset >= 0};
        case Binding::PresetNamed: return {"", 0, v.name[0] != 0};
        case Binding::PresetReady: return {"", 0, ready && v.preset >= 0};
        case Binding::PresetListName: {
            const unsigned n = v.firstPreset + i;
            return {v.namesKnown && v.names && n < 64 && v.names[n][0] ? v.names[n] : "Nome indisponivel"};
        }
        case Binding::PresetListNumber:
            snprintf(output, sizeof(output), "%02u", v.firstPreset + i + 1);
            return {output, float(v.firstPreset + i + 1), true};
        case Binding::PresetListSelected: return {"", 0, v.firstPreset + int(i) == v.preset};
        case Binding::ProjectModified: return {"", 0, v.modified};
        case Binding::TunerNote: return {v.tunerValid ? v.note : "-", 0, v.centered, v.tunerValid};
        case Binding::TunerCents:
            if (!v.tunerValid) return {"SEM SINAL", 0, false, false};
            snprintf(output, sizeof(output), "%+.1f ct", v.cents);
            return {output, v.cents, v.centered};
        case Binding::TunerFrequency:
            if (v.hz <= 0) return {"REF -- Hz", 0, false, false};
            snprintf(output, sizeof(output), "%.0f Hz", v.hz);
            return {output, v.hz, true};
        case Binding::TunerValid: return {v.tunerValid ? "ON" : "OFF", 0, v.tunerValid};
        case Binding::TunerCentered: return {v.tunerValid && v.centered ? "ON" : "OFF", v.cents, v.tunerValid && v.centered, v.tunerValid};
        case Binding::TunerMuted: return {v.muted < 0 ? "MUTE --" : v.muted ? "MUTE ON" : "MUTE OFF", 0, v.muted > 0};
        case Binding::BluetoothConnected: return {v.connected ? "ON" : "OFF", 0, v.connected};
        case Binding::BluetoothStatus: return {v.connected ? "BLE LIGADO" : v.link, 0, v.connected};
        case Binding::BluetoothDeviceName:
            return {bt ? (bt->saved.alias[0] ? bt->saved.alias : bt->saved.name) : ""};
        case Binding::BluetoothHeadline: {
            if (!bt || !device::stable(bt->saved.identity)) return {"Sem dispositivo associado"};
            char address[18];
            device::format(bt->saved.identity, address);
            const char* name = bt->saved.alias[0] ? bt->saved.alias : bt->saved.name[0] ? bt->saved.name : "Nano Cortex";
            snprintf(output, sizeof(output), "%.24s %s%s", name, address, bt->saved.bonded ? " BOND" : "");
            return {output};
        }
        case Binding::BluetoothMessage: return {v.message[0] ? v.message : bt ? bt->message : ""};
        case Binding::BluetoothRowName:
            if (!entry) return {};
            if (bt->saved.alias[0] && device::sameStable(entry->address, bt->saved.identity)) return {bt->saved.alias};
            return {entry->name[0] ? entry->name : "Nano Cortex (sem nome)"};
        case Binding::BluetoothRowMeta: {
            if (!entry) return {};
            char address[18];
            device::format(entry->address, address);
            snprintf(output, sizeof(output), "%s   %d dBm", address, entry->rssi);
            return {output};
        }
        case Binding::BluetoothRowSelected: return {"", 0, entry && device::sameAdvertised(entry->address, v.selected)};
        case Binding::BluetoothRowAssociated: return {"", 0, entry && device::sameStable(entry->address, bt->saved.identity)};
        case Binding::BluetoothRowPresent: return {"", 0, entry != nullptr};
        case Binding::BluetoothScan: return {bt && bt->scanning ? "A PROCURAR" : "SCAN", 0, bt && !bt->saved.released};
        case Binding::BluetoothConnectable: return {"", 0, bt && !bt->saved.released && !bt->connected};
        case Binding::BluetoothDisconnectable: return {"", 0, bt && (bt->connected || bt->scanning)};
        case Binding::BluetoothAuto: return {bt && bt->saved.autoReconnect ? "AUTO ON" : "AUTO OFF", 0, bt && bt->saved.autoReconnect};
        case Binding::BluetoothRelease: return {bt && bt->saved.released ? "RESUME BLE" : "RELEASE BLE", 0, bt && bt->saved.released};
        case Binding::BluetoothSaved: return {"", 0, bt && device::stable(bt->saved.identity)};
        case Binding::EffectActive: return {v.slots[i].state == State::On ? "ON" : "OFF", 0, v.slots[i].state == State::On};
        case Binding::EffectOff: return {"", 0, v.slots[i].state == State::Off};
        case Binding::EffectSlot: return {SlotLabels[i]};
        case Binding::EffectName:
            return {v.slots[i].state == State::Empty ? "Vazio" :
                    v.slots[i].state == State::Unknown ? "Estado indisponivel" :
                    v.slots[i].name ? v.slots[i].name : ""};
        case Binding::EffectStatus:
            switch (v.slots[i].state) {
                case State::On: return {"ON", 0, true};
                case State::Off: return {"OFF"};
                case State::Empty: return {"VAZIO", 0, false, false};
                default: return {"?", 0, false, false};
            }
        case Binding::EffectParameterName: return {v.params[i].label ? v.params[i].label : ""};
        case Binding::EffectParameterValue: return {v.params[i].number ? v.params[i].number : "", v.params[i].position};
        case Binding::EffectParameterPosition: return {"", v.params[i].position};
        case Binding::EffectParameterPresent: return {"", 0, v.params[i].label != nullptr};
        case Binding::EffectParameterMore: return {"", 0, v.paramCount > 3};
        case Binding::ViewHeading: return {v.heading};
        case Binding::ViewMessage: return {v.message};
        case Binding::ViewPendingName: return {v.pendingName};
        case Binding::ViewConfirmTitle: return {v.confirmTitle};
        case Binding::ViewLocked: return {v.locked ? "STAGE LOCK ON" : "STAGE LOCK OFF", 0, v.locked};
        case Binding::ViewUnlocked: return {"", 0, ready};
        case Binding::ViewBrightness: return {"", v.brightness / 100.0f};
        case Binding::ViewCalibrationStep: return {"", 0, v.calibrationStep == i};
        default: return {};
    }
}

bool test(Binding binding, unsigned index, const View& view) {
    char scratch[112];
    return value(binding, index, view, scratch).active;
}

Rect area(const Element& e) { return e.touch.w > 0 ? e.touch : e.rect; }

bool visible(const Element& e, const View& v) {
    return (e.condition == Binding::None || test(e.condition, e.index, v)) &&
           (e.unless == Binding::None || !test(e.unless, e.index, v));
}

struct Visual {
    Element::Style style;
    const char* label;
    const char* additional = "";
    int position = 0;
    bool active = false;
    bool present = true;
    const Asset* art = nullptr;
    uint8_t brightness = 100;

    Visual(Element::Style colors, const char* text) : style(colors), label(text) {}
};

uint32_t overrideColor(uint32_t base, uint32_t alternate) { return alternate == Unset ? base : alternate; }

uint16_t blend565(uint16_t foreground, uint16_t background, unsigned percent) {
    auto channel = [&](unsigned shift, unsigned mask) {
        const unsigned fg = (foreground >> shift) & mask, bg = (background >> shift) & mask;
        return ((fg * percent + bg * (100 - percent) + 50) / 100) << shift;
    };
    return channel(11, 31) | channel(5, 63) | channel(0, 31);
}

Visual describe(const Element& e, const View& v, bool enabled, char (&buffer)[112], char (&extra)[112]) {
    const auto reading = value(e.binding, e.index, v, buffer);
    Visual visual{e.styles[0], e.binding != Binding::None && reading.text[0] ? reading.text : e.text};
    if (visual.style.color == Unset) visual.style.color = White;
    if (e.kind == Kind::Button) {
        if (visual.style.bg == Unset) visual.style.bg = DefaultPanel;
        if (visual.style.border == Unset) visual.style.border = Rule;
    }
    visual.active = e.tint != Binding::None ? test(e.tint, e.index, v) : reading.active;
    visual.present = reading.present;
    bool hasState = e.tint != Binding::None || e.binding != Binding::None || e.enabled != Binding::None;
    if (e.binding == Binding::TunerCentered || e.tint == Binding::TunerCentered) {
        visual.active = v.tunerValid && v.centered;
        hasState = !v.tunerValid || visual.active;
    }
    if (e.kind == Kind::Meter) {
        visual.present = v.tunerValid;
        visual.position = lroundf((constrain(v.cents, -50.0f, 50.0f) + 50.0f) * max(0, e.rect.w - 12) / 100);
    } else if (e.kind == Kind::Slider || e.kind == Kind::Progress) {
        visual.position = lroundf(constrain(reading.number, 0.0f, 1.0f) * max(0, e.rect.w - (e.kind == Kind::Slider)));
    } else if (e.kind == Kind::Knob) {
        visual.position = lroundf(constrain(reading.number, 0.0f, 1.0f) * 270);
    } else if (e.kind == Kind::Chain) {
        const auto status = value(Binding::EffectStatus, e.index, v, buffer);
        visual.active = status.active;
        visual.present = status.present;
        visual.label = value(Binding::EffectName, e.index, v, buffer).text;
        visual.additional = status.text;
        hasState = false;
    } else if (e.kind == Kind::Presets) {
        visual.active = test(Binding::PresetListSelected, e.index, v);
        visual.label = value(Binding::PresetListName, e.index, v, buffer).text;
        visual.additional = value(Binding::PresetListNumber, e.index, v, extra).text;
        hasState = false;
    }
    auto apply = [&](const Element::Style& style) {
        visual.style.color = overrideColor(visual.style.color, style.color);
        visual.style.bg = overrideColor(visual.style.bg, style.bg);
        visual.style.border = overrideColor(visual.style.border, style.border);
    };
    if (!enabled) {
        if (e.kind == Kind::Button) {
            visual.style.color = Quiet;
            visual.style.border = Background;
        }
        apply(e.styles[2]);
    } else if (hasState) {
        apply(e.styles[visual.active ? 1 : 2]);
    }
    visual.art = e.asset;
    for (unsigned i = 0; i < e.variantCount; ++i) {
        if (!strcmp(e.variants[i].key, reading.text)) {
            visual.art = e.variants[i].asset;
            break;
        }
    }
    if (e.footswitch && v.footswitch >= 0) visual.style.color = v.footswitch % 2 ? e.purpleColor : e.yellowColor;
    if (e.dim && v.slots[e.index].state == State::Off) visual.brightness = 42;
    if (e.binding == Binding::ProjectSaveIcon) {
        if (v.save == SaveState::Saved) visual.style.color = e.successColor;
        if (v.save == SaveState::Error) visual.style.color = e.errorColor;
    }
    const auto touch = area(e);
    if (enabled && (e.action != Action::None || e.longAction != Action::None) && v.touching && touch.contains(v.touchStart) && touch.contains(v.touchNow)) {
        apply(e.styles[3]);
    }
    return visual;
}

uint32_t mix(uint32_t hash, uint32_t value) { return (hash ^ value) * 16777619u; }

uint32_t hashString(uint32_t hash, const char* text) {
    while (*text) hash = mix(hash, uint8_t(*text++));
    return mix(hash, 0);
}

uint32_t signature(unsigned i, const Visual& v) {
    uint32_t hash = mix(2166136261u, i);
    hash = mix(hash, v.style.color);
    hash = mix(hash, v.style.bg);
    hash = mix(hash, v.style.border);
    hash = mix(hash, v.active | (v.present << 1));
    hash = mix(hash, reinterpret_cast<uintptr_t>(v.art));
    hash = mix(hash, v.brightness);
    return hashString(hashString(mix(hash, v.position), v.label), v.additional);
}

bool overlap(Rect a, Rect b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

int rounded(Rect r, unsigned radius) { return min(int(radius), min(r.w, r.h) / 2); }

// The same primitives target the sprite or a clipped TFT viewport when the
// small allocation is unavailable.
template<class Display>
void box(Display& d, Rect r, uint32_t bg, uint32_t border, unsigned radius) {
    if (bg != Unset) {
        if (radius) d.fillRoundRect(r.x, r.y, r.w, r.h, rounded(r, radius), bg);
        else d.fillRect(r.x, r.y, r.w, r.h, bg);
    }
    if (border != Unset) {
        if (radius) d.drawRoundRect(r.x, r.y, r.w, r.h, rounded(r, radius), border);
        else d.drawRect(r.x, r.y, r.w, r.h, border);
    }
}

template<class Display>
void label(Display& d, const char* value, Rect r, uint16_t fg, Font font = Font::Classic,
           uint8_t size = 1, uint8_t align = 0, uint8_t valign = 0) {
    if (!value[0] || r.w < 1 || r.h < 1) return;
    char letters[132];
    glyphs(value, letters, sizeof(letters));
    switch (font) {
        case Font::Sans12: d.setFreeFont(&FreeSansBold12pt7b); break;
        case Font::Sans18: d.setFreeFont(&FreeSansBold18pt7b); break;
        case Font::Sans24: d.setFreeFont(&FreeSansBold24pt7b); break;
        default: d.setTextFont(1); break;
    }
    if (font == Font::Sans18 && size == 2 && strlen(letters) > 3) size = 1;
    d.setTextSize(size);
    if (d.textWidth(letters) > r.w) {
        size_t length = strlen(letters);
        // Keep the advertised width even for a box narrower than the ellipsis.
        do {
            if (!length) { letters[0] = 0; break; }
            letters[--length] = 0;
            if (length + 4 <= sizeof(letters)) memcpy(letters + length, "...", 4);
        } while (d.textWidth(letters) > r.w);
    }
    d.setTextDatum(valign * 3 + align);
    d.setTextColor(fg);
    const int x = r.x + (align == 1 ? r.w / 2 : align == 2 ? r.w : 0);
    const int y = r.y + (valign == 1 ? r.h / 2 : valign == 2 ? r.h : 0);
    d.drawString(letters, x, y);
}

template<class Display>
void asset(Display& d, const Asset& a, Rect r, Rect clip, uint8_t brightness, int tint) {
    const unsigned left = max(0, int(clip.x) - r.x), right = min(int(r.w), clip.x + clip.w - r.x);
    const unsigned top = max(0, int(clip.y) - r.y), bottom = min(int(r.h), clip.y + clip.h - r.y);
    for (unsigned y = top; y < bottom; ++y) {
        // One run at a time for flat areas. Pixel data is read directly from flash.
        unsigned start = left;
        int previous = -1;
        for (unsigned x = left; x <= right; ++x) {
            int color = -1;
            const unsigned i = y * a.w + x;
            if (x != right && (!a.mask || (pgm_read_byte(a.mask + i / 8) & (0x80u >> (i % 8))))) {
                if (a.bits == 16) {
                    const auto* bytes = a.pixels + i * 2;
                    color = pgm_read_byte(bytes) | (pgm_read_byte(bytes + 1) << 8);
                } else {
                    const unsigned n = 8 / a.bits;
                    const unsigned index = (pgm_read_byte(a.pixels + i / n) >> ((n - 1 - i % n) * a.bits))
                                         & ((1u << a.bits) - 1);
                    color = pgm_read_word(a.palette + index);
                }
                if (a.colorKey && color == a.key) color = -1;
                if (color >= 0 && tint >= 0) color = color == 0 ? -1 : tint;
                if (color >= 0 && brightness != 100) color = blend565(color, Background, brightness);
            }
            if (color == previous) continue;
            if (previous >= 0) d.drawFastHLine(r.x + start, r.y + y, x - start, previous);
            start = x;
            previous = color;
        }
    }
}

template<class Display>
void meter(Display& d, Rect r, const Visual& v) {
    if (v.style.bg != Unset) box(d, r, v.style.bg, Unset, 0);
    const int left = r.x + min(6, r.w / 2);
    const int span = max(0, r.w - 12);
    const int mid = r.y + r.h * 25 / 37;
    const uint16_t rule = overrideColor(Rule, v.style.border);
    d.drawFastHLine(left, mid, span + 1, rule);
    for (int i = 0; i <= 10; ++i) {
        const int length = max(1, r.h * (i == 5 ? 13 : i % 5 == 0 ? 9 : 5) / 37);
        d.drawFastVLine(left + span * i / 10, mid - length / 2, length, i == 5 ? Quiet : rule);
    }
    if (!v.present) return;
    const int marker = left + v.position;
    const int tip = r.y + r.h * 12 / 37, top = r.y + r.h * 4 / 37;
    d.fillTriangle(marker - 5, top, marker + 5, top, marker, tip, v.style.color);
    d.drawFastVLine(marker, tip + 2, r.h * 21 / 37, v.style.color);
}

template<class Display>
void row(Display& d, Rect r, const Element& e, const Visual& v) {
    const auto base = v.style.color;
    const auto active = overrideColor(base, e.styles[1].color);
    const auto quiet = overrideColor(Quiet, e.styles[2].color);
    auto fg = [&](uint32_t fgColor) { return v.style.color == e.styles[3].color ? v.style.color : fgColor; };
    box(d, r, v.style.bg, Unset, e.radius);
    if (e.kind == Kind::Chain && e.compact) {
        const auto color = v.active ? active : v.present ? quiet : base;
        d.drawFastHLine(r.x, r.y, r.w, fg(color));
        label(d, SlotLabels[e.index], {r.x, int16_t(r.y + r.h * 13 / 40 - 4), r.w, 8}, fg(color), e.font, e.size, 1, 1);
        label(d, v.additional, {r.x, int16_t(r.y + r.h * 27 / 40 - 4), r.w, 8}, fg(v.active ? active : quiet), e.font, e.size, 1, 1);
        return;
    }
    d.fillRect(r.x, r.y, min(3, int(r.w)), r.h, fg(v.active ? active : overrideColor(Rule, v.style.border)));
    const int y = r.y + r.h / 2 - 4;
    if (e.kind == Kind::Presets) {
        label(d, v.additional, {int16_t(r.x + 9), int16_t(y + 1), 24, 8}, fg(v.active ? active : quiet), e.font, e.size);
        label(d, v.label, {int16_t(r.x + 33), int16_t(y + 1), int16_t(r.w - 47), 8}, fg(v.active ? base : quiet), e.font, e.size);
    } else {
        const int start = min(62, r.w / 3), end = min(27, r.w / 4);
        label(d, SlotLabels[e.index], {int16_t(r.x + 10), int16_t(y), int16_t(start - 10), 8}, fg(v.active ? active : quiet), e.font, e.size);
        label(d, v.label, {int16_t(r.x + start), int16_t(y), int16_t(r.w - start - end), 8}, fg(v.active ? base : quiet), e.font, e.size);
        if (v.present)
            label(d, v.additional, {int16_t(r.x + r.w - end), int16_t(y), int16_t(end - 7), 8}, fg(v.active ? active : quiet), e.font, e.size, 2);
    }
}

template<class Display>
void drawElement(Display& d, Rect r, Rect clip, const Element& e, const Visual& v) {
    const auto fg = v.style.color, bg = v.style.bg, border = v.style.border;
    const int radius = (min(r.w, r.h) - 1) / 2;
    const int cx = r.x + r.w / 2, cy = r.y + r.h / 2;
    switch (e.kind) {
        case Kind::Image: case Kind::Icon:
            box(d, r, bg, Unset, e.radius);
            if (v.art) asset(d, *v.art, r, clip, v.brightness, e.maskTint ? int(fg) : -1);
            box(d, r, Unset, border, e.radius);
            break;
        case Kind::Text: case Kind::Dynamic: case Kind::Button:
            box(d, r, bg, border, e.radius);
            label(d, v.label, r, fg, e.font, e.size, e.align, e.valign);
            break;
        case Kind::Circle: case Kind::Led:
            d.fillCircle(cx, cy, radius, overrideColor(fg, bg));
            if (border != Unset) d.drawCircle(cx, cy, radius, border);
            break;
        case Kind::Line: d.drawLine(r.x, r.y, r.x + r.w - 1, r.y + r.h - 1, fg); break;
        case Kind::Slider: case Kind::Progress:
            box(d, r, overrideColor(Rule, bg), border, e.radius);
            if (v.position > 0) box(d, {r.x, r.y, int16_t(v.position), r.h}, fg, Unset, e.radius);
            break;
        case Kind::Knob: {
            d.fillCircle(cx, cy, radius, overrideColor(DefaultPanel, bg));
            d.drawCircle(cx, cy, radius, overrideColor(Rule, border));
            const float angle = (v.position + 135) * DEG_TO_RAD;
            d.drawLine(cx, cy, cx + lroundf(cosf(angle) * radius), cy + lroundf(sinf(angle) * radius), fg);
            break;
        }
        case Kind::Switch:
            box(d, r, overrideColor(Rule, bg), border, min(r.w, r.h) / 2);
            d.fillCircle(v.active ? r.x + r.w - radius - 1 : r.x + radius, cy, max(0, radius - 2), fg);
            break;
        case Kind::Meter: meter(d, r, v); break;
        case Kind::Chain: case Kind::Presets: row(d, r, e, v); break;
        default: box(d, r, bg, border, e.radius); break;
    }
}

template<class Display>
void compose(Display& d, Rect screen, const Layout& layout, const View& view, bool buffered) {
    const int dx = buffered ? screen.x : 0, dy = buffered ? screen.y : 0;
    const Rect clip{int16_t(screen.x - dx), int16_t(screen.y - dy), screen.w, screen.h};
    d.setViewport(clip.x, clip.y, clip.w, clip.h, false);
    d.fillRect(clip.x, clip.y, clip.w, clip.h, Background);
    for (unsigned i = 0; i < layout.count; ++i) {
        const auto& e = layout.elements[i];
        if (!(hitFlags[i] & 1) || !overlap(e.rect, screen)) continue;
        const Rect local{int16_t(e.rect.x - dx), int16_t(e.rect.y - dy), e.rect.w, e.rect.h};
        const int x = max(local.x, clip.x), y = max(local.y, clip.y);
        d.setViewport(x, y, min(local.x + local.w, clip.x + clip.w) - x,
                      min(local.y + local.h, clip.y + clip.h) - y, false);
        char value[112], extra[112];
        auto v = describe(e, view, hitFlags[i] & 2, value, extra);
        if (e.binding == Binding::ProjectSaveIcon && e.pulseMs && view.save == SaveState::Dirty) {
            const float phase = float((uint32_t(pulseBucket) * 50) % e.pulseMs) / e.pulseMs;
            const auto level = e.pulseMin + lroundf((e.pulseMax - e.pulseMin) * (1 - cosf(TWO_PI * phase)) / 2);
            v.style.color = blend565(v.style.color, overrideColor(Background, v.style.bg), level);
        }
        drawElement(d, local, clip, e, v);
        d.resetViewport();
    }
    d.resetViewport();
}

void readRegister(uint8_t command, uint8_t (&bytes)[4]) {
    auto& spi = tft.getSPIinstance();
    spi.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
    digitalWrite(TFT_CS, LOW);
    digitalWrite(TFT_DC, LOW);
    spi.transfer(command);
    digitalWrite(TFT_DC, HIGH);
    for (auto& byte : bytes) byte = spi.transfer(0);
    digitalWrite(TFT_CS, HIGH);
    spi.endTransaction();
}

}

void identify() {
    uint8_t id[4], ili[4];
    readRegister(0x04, id);
    readRegister(0xd3, ili);
    Serial.printf("LCD driver=%s geometria=%dx%d GPIO_BL=%d RDDID=%02X %02X %02X %02X D3=%02X %02X %02X %02X\n",
                  Driver, tft.width(), tft.height(), TFT_BL,
                  id[0], id[1], id[2], id[3], ili[0], ili[1], ili[2], ili[3]);
    // RDDID on the ST7789 includes one dummy clock before the 24 ID bits.
    uint8_t decoded[3];
    for (unsigned i = 0; i < sizeof(decoded); ++i) {
        decoded[i] = (id[i] << 1) | (id[i + 1] >> 7);
    }
    const bool st = (decoded[0] == 0x85 && decoded[1] == 0x85 && decoded[2] == 0x52) ||
                    (decoded[0] == 0x81 && decoded[1] == 0x81 && decoded[2] == 0xb3);
    Serial.printf("LCD RDDID alinhado=%02X %02X %02X%s\n",
                  decoded[0], decoded[1], decoded[2], st ? " (assinatura ST7789)" : "");
}

void begin() {
    tft.init();
    tft.setRotation(1);
    ledcSetup(BacklightChannel, 12000, 8);
    ledcAttachPin(TFT_BL, BacklightChannel);
    tile.setColorDepth(16);
    tile.createSprite(TileWidth, TileHeight);
    identify();
}


void brightness(uint8_t percent) {
    ledcWrite(BacklightChannel, min(255, percent * 255 / 100));
}

void render(const View& v) {
    const bool animate = v.now - lastPulseFrame >= 50;
    if (animate) {
        lastPulseFrame = v.now;
        pulseBucket = v.now / 50;
    }
    const bool newPage = firstFrame || lastPage != v.page;
    if (newPage) {
        memset(valid, 0, sizeof(valid));
        lastPage = v.page;
        firstFrame = false;
        nextTile = 0;
    }
    const auto& layout = layouts[unsigned(v.page)];
    uint32_t desired[Tiles] = {};
    for (unsigned i = 0; i < layout.count; ++i) {
        const auto& e = layout.elements[i];
        hitFlags[i] = 0;
        if (!visible(e, v)) continue;
        const bool enabled = e.enabled == Binding::None || test(e.enabled, e.index, v);
        hitFlags[i] = enabled ? 3 : 1;
        char value[112], extra[112];
        const auto key = signature(i, describe(e, v, enabled, value, extra));
        const int right = (e.rect.x + e.rect.w - 1) / TileWidth;
        const int bottom = (e.rect.y + e.rect.h - 1) / TileHeight;
        for (int y = e.rect.y / TileHeight; y <= bottom; ++y)
            for (int x = e.rect.x / TileWidth; x <= right; ++x)
                desired[y * Columns + x] = mix(desired[y * Columns + x], key);
    }
    const uint32_t started = micros();
    for (int scanned = 0; scanned < Tiles; ++scanned) {
        const unsigned n = nextTile;
        nextTile = (nextTile + 1) % Tiles;
        if (valid[n] && desired[n] == drawn[n]) continue;
        const Rect rect{int16_t(n % Columns * TileWidth), int16_t(n / Columns * TileHeight), TileWidth, TileHeight};
        if (tile.getPointer()) {
            compose(tile, rect, layout, v, true);
            tile.pushSprite(rect.x, rect.y);
        } else {
            compose(tft, rect, layout, v, false);
        }
        valid[n] = true;
        drawn[n] = desired[n];
        // Return regularly to the touch and BLE consumers, even on a full page change.
        if (micros() - started >= 7500) break;
    }
    if (animate && !newPage && v.save == SaveState::Dirty) {
        for (unsigned i = 0; i < layout.count; ++i) {
            const auto& e = layout.elements[i];
            if (!(hitFlags[i] & 1) || e.binding != Binding::ProjectSaveIcon || !e.pulseMs) continue;
            compose(tft, e.rect, layout, v, false);
        }
    }
}

namespace ui {
namespace {
Hit findHit(Page page, Point point, Action only, bool prolonged) {
    if (!firstFrame && page == lastPage) {
        const auto& layout = layouts[unsigned(page)];
        for (int i = layout.count - 1; i >= 0; --i) {
            const auto& e = layout.elements[i];
            const auto action = prolonged ? e.longAction : e.action;
            if (hitFlags[i] == 3 && action != Action::None && (only == Action::None || action == only)
                && area(e).contains(point)) return {action, prolonged ? e.longArg : e.arg, e.rect};
        }
    }
    return {Action::None, 0, {}};
}
}
Hit hit(Page page, Point point, Action only) { return findHit(page, point, only, false); }
Hit hit(Page page, Point point) { return hit(page, point, Action::None); }
Hit longHit(Page page, Point point) { return findHit(page, point, Action::None, true); }
}
}
