#include "Panel.h"

#include <TFT_eSPI.h>
#include <cstring>

namespace panel {
namespace {

TFT_eSPI tft;
TFT_eSprite region(&tft);
constexpr uint16_t rgb(unsigned hex) {
    return ((hex >> 8) & 0xf800) | ((hex >> 5) & 0x07e0) | ((hex >> 3) & 0x001f);
}
constexpr uint16_t Background = rgb(0x080808);
constexpr uint16_t Panel = rgb(0x202020);
constexpr uint16_t Red = rgb(0xBE2828);
constexpr uint16_t Quiet = rgb(0x777777);
constexpr uint16_t Rule = rgb(0x353535);
constexpr uint16_t White = rgb(0xDEDEDE);
constexpr uint16_t Green = rgb(0x80CC90);
constexpr uint16_t Amber = rgb(0xC99547);
constexpr int Center = 160;

#if defined(ST7789_DRIVER)
constexpr char Driver[] = "ST7789";
#else
constexpr char Driver[] = "ILI9341_2";
#endif


constexpr unsigned BacklightChannel = 7;
constexpr const char* SlotLabels[] = {"PRE1", "PRE2", "CAP", "CAB", "POST1", "POST2", "POST3"};
Page lastPage;
bool firstFrame = true;
uint32_t sections[14] = {};
void text(const char* label, int x, int y, uint8_t datum, uint8_t size,
          uint16_t color, uint16_t bg = Background) {
    tft.setTextFont(1);
    tft.setTextDatum(datum);
    tft.setTextSize(size);
    tft.setTextColor(color, bg);
    tft.drawString(label, x, y);
}

void displayText(const char* label, int x, int y, uint8_t datum, uint8_t size,
                 uint16_t color, const GFXfont* font = &FreeSansBold24pt7b) {
    tft.setFreeFont(font);
    tft.setTextDatum(datum);
    tft.setTextSize(size);
    tft.setTextColor(color);
    tft.drawString(label, x, y);
    tft.setTextFont(1);
}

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


uint32_t hash(uint32_t seed, const char* value) {
    if (value) while (*value) seed = (seed ^ uint8_t(*value++)) * 16777619u;
    return seed;
}

bool changed(unsigned id, uint32_t signature) {
    if (!firstFrame && sections[id] == signature) return false;
    sections[id] = signature;
    return true;
}

void fitted(const char* label, Rect r, uint16_t fg, uint16_t bg, uint8_t size = 1) {
    char display[65];
    glyphs(label, display, sizeof(display));
    const unsigned max = r.w / (6 * size);
    if (max >= 4 && strlen(display) > max) {
        strcpy(display + max - 3, "...");
    }
    text(display, r.x, r.y, TL_DATUM, size, fg, bg);
}

void button(Rect r, const char* label, bool enabled = true, uint16_t fg = White) {
    tft.fillRect(r.x, r.y, r.w, r.h, Panel);
    tft.drawRect(r.x, r.y, r.w, r.h, enabled ? Rule : Background);
    text(label, r.x + r.w / 2, r.y + r.h / 2, MC_DATUM, 1, enabled ? fg : Quiet, Panel);
}

void title(const char* label, const View& view) {
    text(label, 10, 48, TL_DATUM, 1, Quiet);
    if (view.modified) text("MODIFIED", 310, 48, TR_DATUM, 1, Amber);
}

void head(const View& view) {
    if (!changed(0, hash(19 + view.connected + 2 * view.locked, view.link))) return;
    tft.fillRect(0, 0, 320, 36, Panel);
    text("NEO", 10, 10, TL_DATUM, 2, Red, Panel);
    text("CORTEX", 46, 10, TL_DATUM, 2, White, Panel);
    if (view.locked) text("LOCK", 178, 15, TR_DATUM, 1, Amber, Panel);
    const char* status = view.connected ? "BLE LIGADO" : view.link;
    text(status, 295, 15, TR_DATUM, 1, Quiet, Panel);
    tft.fillCircle(308, 18, 3, view.connected ? Green : Quiet);
    tft.drawFastHLine(0, 36, 320, Rule);
}

void footerButtons(const char* a, const char* b, const char* c, const char* d, unsigned enabled = 15) {
    const char* labels[] = {a,b,c,d};
    uint32_t signature = enabled + 27;
    for (auto* label : labels) signature = hash(signature + 1, label);
    if (!changed(13, signature)) return;
    for (unsigned i = 0; i < 4; ++i) {
        if (labels[i][0]) button(footer(i), labels[i], enabled & (1u << i));
        else tft.fillRect(footer(i).x, 204, 73, 31, Background);
    }
}

void slots(const View& view) {
    for (unsigned i = 0; i < 7; ++i) {
        const Slot& slot = view.slots[i];
        if (!changed(3 + i, hash(unsigned(slot.state) + 71, slot.name))) continue;
        const Rect r = signalSlot(i);
        const uint16_t fg = slot.state == State::On ? Red : slot.state == State::Off ? Quiet : White;
        tft.fillRect(r.x, r.y, r.w, r.h, Panel);
        tft.drawFastHLine(r.x, r.y, r.w, fg);
        text(SlotLabels[i], r.x + r.w / 2, r.y + 13, MC_DATUM, 1, fg, Panel);
        const char* state = slot.state == State::Empty ? "VAZIO" : slot.state == State::Unknown ? "?" :
                            slot.state == State::On ? "ON" : "OFF";
        text(state, r.x + r.w / 2, r.y + 27, MC_DATUM, 1,
             slot.state == State::On ? Red : Quiet, Panel);
    }
}

void chain(const View& view) {
    for (unsigned i = 0; i < 7; ++i) {
        const auto& slot = view.slots[i];
        if (!changed(3 + i, hash(unsigned(slot.state) + 71, slot.name))) continue;
        const Rect r = chainRow(i);
        const bool active = slot.state == State::On;
        tft.fillRect(r.x, r.y, r.w, r.h, Panel);
        tft.fillRect(r.x, r.y, 3, r.h, active ? Red : Rule);
        text(SlotLabels[i], 20, r.y + 5, TL_DATUM, 1, active ? Red : Quiet, Panel);
        const char* name = slot.state == State::Empty ? "Vazio" :
                           slot.state == State::Unknown ? "Estado indisponivel" : slot.name;
        fitted(name, {72, int16_t(r.y + 5), 201, 9}, active ? White : Quiet, Panel);
        const char* label = active ? "ON" : slot.state == State::Off ? "OFF" : "";
        text(label, 303, r.y + 5, TR_DATUM, 1, active ? Red : Quiet, Panel);
    }
}

void performance(const View& v) {
    if (changed(1, hash(113 + (v.preset + 1) * 23 + v.bank * 5 + v.modified, v.name))) {
        tft.fillRect(0, 41, 320, 95, Background);
        title("PERFORMANCE", v);
        tft.fillRect(9, 64, 302, 70, Panel);
        char index[8] = "--", bank[18] = {};
        if (v.preset >= 0) snprintf(index, sizeof(index), "%02d", v.preset + 1);
        if (v.bank) snprintf(bank, sizeof(bank), "BANCO CAP %u", v.bank);
        if (v.name[0]) {
            char name[65];
            glyphs(v.name, name, sizeof(name));
            tft.setFreeFont(&FreeSansBold12pt7b);
            tft.setTextSize(1);
            if (tft.textWidth(name) > 255) {
                size_t len = min(strlen(name) - 1, sizeof(name) - 4);
                do {
                    memcpy(name + len, "...", 4);
                } while (tft.textWidth(name) > 255 && len--);
            }
            displayText(name, 19, 92, ML_DATUM, 1, White, &FreeSansBold12pt7b);
        } else {
            text(v.preset >= 0 ? "Nome indisponivel" : "A aguardar o preset",
                 19, 84, TL_DATUM, 1, Quiet, Panel);
        }
        displayText(index, 302, 97, MR_DATUM, 1, Red);
        text(bank, 19, 119, TL_DATUM, 1, Quiet, Panel);
    }
    slots(v);
    footerButtons("PREV", "NEXT", "EDIT", "TUNER",
                  4 | (v.connected && !v.locked && v.preset >= 0 ? 3 : 0) | (v.connected && !v.locked ? 8 : 0));
}

template<class Display>
void paintMeter(Display& display, int x, int y, int marker, uint16_t fg) {
    display.fillRect(x, y, 292, 37, Background);
    display.drawFastHLine(x + 6, y + 25, 281, Rule);
    for (int i = 0; i <= 10; ++i) {
        const int tick = i == 5 ? 13 : (i % 5 == 0 ? 9 : 5);
        display.drawFastVLine(x + 6 + i * 28, y + 25 - tick / 2, tick, i == 5 ? Quiet : Rule);
    }
    if (marker) {
        const int m = x + marker - 14;
        display.fillTriangle(m - 5, y + 4, m + 5, y + 4, m, y + 12, fg);
        display.drawFastVLine(m, y + 14, 21, fg);
    }
}

void tuner(const View& v) {
    if (firstFrame) {
        title("AFINADOR", v);
        text("-50", 20, 187, TL_DATUM, 1, Quiet);
        text("0", 160, 187, TC_DATUM, 1, Quiet);
        text("+50", 300, 187, TR_DATUM, 1, Quiet);
    }
    const uint16_t fg = !v.tunerValid ? Quiet : v.centered ? Green : Red;
    const char* note = v.tunerValid ? v.note : "-";
    if (changed(1, hash(fg, note))) {
        char label[16];
        glyphs(note, label, sizeof(label));
        // Compose this small region off screen to avoid erasing the note between frames.
        if (region.getPointer()) {
            region.fillSprite(Background);
            region.setFreeFont(&FreeSansBold18pt7b);
            region.setTextSize(strlen(label) <= 3 ? 2 : 1);
            region.setTextDatum(MC_DATUM);
            region.setTextColor(fg);
            region.drawString(label, 110, 31);
            region.pushSprite(50, 57, 0, 0, 220, 64);
        } else {
            tft.fillRect(50, 57, 220, 64, Background);
            displayText(label, 160, 88, MC_DATUM, 2, fg, &FreeSansBold18pt7b);
        }
    }
    char cents[24] = "SEM SINAL";
    if (v.tunerValid) snprintf(cents, sizeof(cents), "%+.1f ct", v.cents);
    if (changed(2, hash(fg, cents))) {
        tft.fillRect(46, 123, 228, 17, Background);
        text(cents, 160, 132, MC_DATUM, 2, fg);
    }
    const int marker = v.tunerValid ? 20 + lroundf((constrain(v.cents, -50.0f, 50.0f) + 50) * 2.8f) : 0;
    if (changed(3, (fg << 9) | marker)) {
        if (region.getPointer()) {
            paintMeter(region, 0, 0, marker, fg);
            region.pushSprite(14, 147, 0, 0, 292, 37);
        } else paintMeter(tft, 14, 147, marker, fg);
    }
    char hz[24] = "REF -- Hz", mute[20] = "MUTE --";
    if (v.hz > 0) snprintf(hz, sizeof(hz), "%.0f Hz", v.hz);
    if (v.muted >= 0) snprintf(mute, sizeof(mute), "MUTE %s", v.muted ? "ON" : "OFF");
    footerButtons("EXIT", hz, mute, "", v.connected && !v.locked ? 7 : 0);
}

void browser(const View& v) {
    if (firstFrame) title("PRESET BROWSER", v);
    for (unsigned row = 0; row < 5; ++row) {
        const unsigned index = v.firstPreset + row;
        const Rect r = listRow(row);
        const bool active = int(index) == v.preset;
        const char* name = v.namesKnown && v.names[index][0] ? v.names[index] : "Nome indisponivel";
        if (!changed(row + 2, hash(index * 17 + active, name))) continue;
        tft.fillRect(r.x, r.y, r.w, r.h, Panel);
        tft.fillRect(r.x, r.y, 3, r.h, active ? Red : Rule);
        char number[5];
        snprintf(number, sizeof(number), "%02u", index + 1);
        text(number, 19, r.y + 9, TL_DATUM, 1, active ? Red : Quiet, Panel);
        fitted(name, {43, int16_t(r.y + 9), 253, 10}, active ? White : Quiet, Panel);
    }
    footerButtons("BACK", "UP", "DOWN", "", 7);
}

void parameters(const View& v) {
    if (changed(1, hash(22 + v.modified, v.heading))) {
        tft.fillRect(0, 41, 320, 50, Background);
        title("PARAMETER EDITOR", v);
        fitted(v.heading, {10, 67, 300, 18}, White, Background, 2);
    }
    for (unsigned i = 0; i < 3; ++i) {
        const Parameter& p = v.params[i];
        const int length = lroundf(constrain(p.position, 0.0f, 1.0f) * 289);
        if (!changed(i + 2, hash(hash(23 + length, p.label), p.number))) continue;
        const int y = 93 + 35 * i;
        tft.fillRect(10, y, 300, 33, Panel);
        if (!p.label) continue;
        fitted(p.label, {15, int16_t(y + 4), 194, 13}, White, Panel);
        text(p.number, 303, y + 4, TR_DATUM, 1, White, Panel);
        tft.fillRect(15, y + 19, 290, 7, Rule);
        if (length) tft.fillRect(15, y + 19, length, 7, Red);
    }
    footerButtons("BACK", "CANCEL", v.paramCount > 3 ? "MORE" : "", "SAVE",
                  1 | (v.connected && !v.locked ? 10 : 0) | (v.paramCount > 3 ? 4 : 0));
}

void settings(const View& v) {
    if (changed(1, hash(8 + 256 * v.locked, v.message))) {
        tft.fillRect(0, 41, 320, 157, Background);
        title("SETTINGS", v);
        button({10, 67, 146, 34}, "BLUETOOTH");
        button({164, 67, 146, 34}, v.locked ? "STAGE LOCK ON" : "STAGE LOCK OFF", true,
               v.locked ? Amber : White);
        button({10, 108, 146, 34}, "TOUCH CAL");
        button({164, 108, 146, 34}, "BLE DIAG");
        text("BRILHO", 10, 155, TL_DATUM, 1, Quiet);
        fitted(v.message[0] ? v.message : "NeoCortex v0.2", {10, 180, 300, 12}, White, Background);
        tft.fillRect(72, 152, 231, 13, Rule);
        tft.fillRect(72, 152, 231 * v.brightness / 100, 13, Red);
    } else if (changed(2, v.brightness)) {
        tft.fillRect(72, 152, 231, 13, Rule);
        tft.fillRect(72, 152, 231 * v.brightness / 100, 13, Red);
    }
    footerButtons("BACK", "", "", "");
}

void bluetooth(const View& v) {
    if (!v.bluetooth) return;
    const auto& bt = *v.bluetooth;
    const bool saved = device::stable(bt.saved.identity);
    const char* message = v.message[0] ? v.message : bt.message;
    uint32_t headingSignature = hash(15 + bt.connected + 2 * bt.saved.bonded + 4 * saved, message);
    headingSignature = hash(headingSignature, bt.saved.alias[0] ? bt.saved.alias : bt.saved.name);
    if (changed(1, headingSignature)) {
        tft.fillRect(0, 40, 320, 42, Background);
        title("BLUETOOTH", v);
        char identity[18];
        device::format(bt.saved.identity, identity);
        char headline[65];
        const char* name = bt.saved.alias[0] ? bt.saved.alias : bt.saved.name[0] ? bt.saved.name : "Nano Cortex";
        if (saved) {
            snprintf(headline, sizeof(headline), "%.24s %s%s", name, identity, bt.saved.bonded ? " BOND" : "");
        } else strlcpy(headline, "Sem dispositivo associado", sizeof(headline));
        fitted(headline, {10, 58, 300, 9}, bt.connected ? Green : White, Background);
        fitted(message, {10, 70, 300, 9}, Quiet, Background);
    }
    for (unsigned row = 0; row < 3; ++row) {
        const unsigned index = v.firstDevice + row;
        const Rect r = deviceRow(row);
        if (index >= bt.count) {
            if (changed(2 + row, 0)) tft.fillRect(r.x, r.y, r.w, r.h, Background);
            continue;
        }
        const auto& entry = bt.found[index];
        const bool selected = device::sameAdvertised(entry.address, v.selected);
        const bool associated = device::sameStable(entry.address, bt.saved.identity);
        char address[18], meta[38];
        device::format(entry.address, address);
        snprintf(meta, sizeof(meta), "%s   %d dBm", address, entry.rssi);
        const char* name = associated && bt.saved.alias[0] ? bt.saved.alias :
                           entry.name[0] ? entry.name : "Nano Cortex (sem nome)";
        if (!changed(2 + row, hash(hash(73 + selected + 2 * associated, name), meta))) continue;
        tft.fillRect(r.x, r.y, r.w, r.h, Panel);
        tft.fillRect(r.x, r.y, 3, r.h, selected ? Red : associated ? Green : Rule);
        fitted(name, {17, int16_t(r.y + 3), 280, 9}, White, Panel);
        fitted(meta, {17, int16_t(r.y + 13), 280, 9}, Quiet, Panel);
    }
    if (changed(7, 9 + bt.scanning + 2 * bt.saved.released + 4 * bt.saved.autoReconnect +
                    8 * bt.connected + 16 * saved)) {
        button(bluetoothAction(0, 0), bt.scanning ? "A PROCURAR" : "SCAN", !bt.saved.released);
        button(bluetoothAction(0, 1), "CONNECT", !bt.saved.released && !bt.connected);
        button(bluetoothAction(0, 2), "DISCONNECT", bt.connected || bt.scanning);
        button(bluetoothAction(1, 0), bt.saved.autoReconnect ? "AUTO ON" : "AUTO OFF", true,
               bt.saved.autoReconnect ? Green : Quiet);
        button(bluetoothAction(1, 1), bt.saved.released ? "RESUME BLE" : "RELEASE BLE");
        button(bluetoothAction(1, 2), "FORGET DEVICE", saved);
    }
    footerButtons("BACK", "UP", "DOWN", "ALIAS", 7 | (saved ? 8 : 0));
}

void savePage(const View& v) {
    if (changed(1, hash(hash(hash(48 + v.modified, v.heading), v.message), v.pendingName))) {
        tft.fillRect(0, 41, 320, 157, Background);
        title(v.page == Page::Confirm ? v.confirmTitle : "SAVE PRESET", v);
        fitted(v.heading, {10, 77, 300, 17}, White, Background, 2);
        fitted(v.message, {10, 114, 300, 16}, v.modified ? Amber : Quiet, Background);
        if (v.page == Page::Confirm && v.pendingName[0]) {
            fitted(v.pendingName, {10, 146, 300, 16}, White, Background);
        }
    }
    if (v.page == Page::Confirm) footerButtons("CANCEL", "", "", "CONFIRM",
                                               v.connected && !v.locked ? 9 : 1);
    else footerButtons("CANCEL", "SAVE", "SAVE AS", "RENAME", v.connected && !v.locked ? 15 : 1);
}

void keyboard(const View& v) {
    if (firstFrame) {
        title(v.page == Page::Alias ? "NOME LOCAL DO DISPOSITIVO" : "NOME DO PRESET", v);
        for (unsigned i = 0; Keys[i]; ++i) {
            char label[] = {Keys[i] == ' ' ? '_' : Keys[i], 0};
            button(key(i), label);
        }
    }
    if (changed(1, hash(hash(44, v.pendingName), v.message))) {
        tft.fillRect(10, 63, 300, 15, Panel);
        fitted(v.pendingName, {13, 66, 294, 10}, White, Panel);
        tft.fillRect(10, 191, 300, 12, Background);
        fitted(v.message, {10, 192, 300, 9}, Amber, Background);
    }
    footerButtons("CANCEL", "APAGAR", "", v.page == Page::Alias ? "GUARDAR" : "CONTINUAR");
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
    region.setColorDepth(8);
    region.createSprite(292, 64);
    identify();
}


void brightness(uint8_t percent) {
    ledcWrite(BacklightChannel, min(255, percent * 255 / 100));
}

void render(const View& v) {
    firstFrame |= lastPage != v.page;
    if (firstFrame) {
        tft.fillScreen(Background);
        lastPage = v.page;
    }
    head(v);
    switch (v.page) {
        case Page::Performance: performance(v); break;
        case Page::Tuner: tuner(v); break;
        case Page::Browser: browser(v); break;
        case Page::Signal:
            if (changed(1, 25 + v.modified)) {
                tft.fillRect(0, 42, 320, 22, Background);
                title("SIGNAL CHAIN", v);
            }
            chain(v);
            footerButtons("BACK", "", "", "SAVE", v.connected && !v.locked ? 9 : 1);
            break;
        case Page::Parameters: parameters(v); break;
        case Page::Settings: settings(v); break;
        case Page::Bluetooth: bluetooth(v); break;
        case Page::Save: case Page::Confirm: savePage(v); break;
        case Page::Name: case Page::Alias: keyboard(v); break;
        case Page::Calibrate:
            if (changed(1, 7 + v.calibrationStep)) {
                tft.fillRect(0, 41, 320, 199, Background);
                text("Toque nas quatro cruzes", 160, 114, MC_DATUM, 1, White);
                const auto p = corner(v.calibrationStep);
                tft.drawFastHLine(p.x - 8, p.y, 17, Red);
                tft.drawFastVLine(p.x, p.y - 8, 17, Red);
            }
            break;
    }
    firstFrame = false;
}

}
