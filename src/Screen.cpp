#include "Screen.h"

#include <TFT_eSPI.h>
#include <cstring>

namespace screen {
namespace {

TFT_eSPI tft;
constexpr uint16_t Background = 0x0841;
constexpr uint16_t Panel = 0x1082;
constexpr uint16_t Quiet = 0x9cf3;
constexpr uint16_t Rule = 0x39e7;
constexpr uint16_t White = TFT_WHITE;
constexpr int Center = 160;

#if defined(ST7789_DRIVER)
constexpr char Driver[] = "ST7789";
#else
constexpr char Driver[] = "ILI9341_2";
#endif

enum class Page { Connection, Performance, Tuner };

uint32_t testUntil;
bool redraw = true;
Page lastPage;
char lastLink[32], lastNote[16], lastCents[24], lastHz[24], lastMute[24];
char lastPreset[65];
int lastPresetIndex = -1;
int lastNeedle = -2;
bool lastCentered;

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

void meter(int needle, bool centered) {
    tft.fillRect(18, 152, 284, 37, Background);
    tft.drawFastHLine(24, 178, 273, Rule);
    for (int i = 0; i <= 10; ++i) {
        const int x = 24 + i * 272 / 10;
        const int tick = i == 5 ? 13 : (i % 5 == 0 ? 9 : 5);
        tft.drawFastVLine(x, 178 - tick / 2, tick, i == 5 ? Quiet : Rule);
    }
    if (needle >= 0) {
        tft.fillTriangle(needle - 5, 154, needle + 5, 154, needle, 162, White);
        tft.drawFastVLine(needle, 165, 21, White);
        if (centered) tft.drawRoundRect(Center - 10, 168, 21, 21, 4, Quiet);
    }
}

void header(const View& view) {
    tft.fillRect(0, 0, 320, 38, Panel);
    text("NEOCORTEX", 15, 11, TL_DATUM, 2, White, Panel);
    tft.drawFastHLine(0, 38, 320, Rule);
    const char* status = view.connected ? "BLE LIGADO" : view.link;
    tft.fillCircle(306, 19, 3, view.connected ? White : Quiet);
    text(status, 294, 16, TR_DATUM, 1, Quiet, Panel);
}

void drawPresetName(const char* name) {
    char display[65];
    glyphs(name, display, sizeof(display));
    tft.setFreeFont(&FreeSansBold18pt7b);
    tft.setTextSize(1);
    constexpr int TextWidth = 266;
    if (tft.textWidth(display) <= TextWidth) {
        displayText(display, 28, 163, ML_DATUM, 1, White, &FreeSansBold18pt7b);
        return;
    }
    char first[65] = {};
    size_t limit = 0, space = 0;
    for (; display[limit]; ++limit) {
        first[limit] = display[limit];
        if (tft.textWidth(first) > TextWidth) {
            first[limit] = 0;
            break;
        }
        if (display[limit] == ' ') space = limit;
    }
    const size_t split = space ? space : limit;
    first[split] = 0;
    const char* rest = display + split;
    while (*rest == ' ') ++rest;
    char second[65];
    strlcpy(second, rest, sizeof(second));
    if (tft.textWidth(second) > TextWidth) {
        size_t kept = min(strlen(second) - 1, sizeof(second) - 4);
        while (true) {
            strcpy(second + kept, "...");
            if (!kept || tft.textWidth(second) <= TextWidth) break;
            --kept;
        }
    }
    displayText(first, 28, 148, ML_DATUM, 1, White, &FreeSansBold18pt7b);
    displayText(second, 28, 181, ML_DATUM, 1, White, &FreeSansBold18pt7b);
}

void performance(const View& view) {
    tft.fillRect(15, 72, 290, 142, Background);
    tft.fillRoundRect(15, 72, 290, 142, 9, Panel);
    tft.drawRoundRect(15, 72, 290, 142, 9, Rule);
    text("PRESET ATIVO", 28, 83, TL_DATUM, 1, Quiet, Panel);
    char index[8] = "--";
    if (view.presetIndex >= 0) snprintf(index, sizeof(index), "%02d", view.presetIndex + 1);
    displayText(index, 28, 113, ML_DATUM, 1, White);
    tft.drawFastHLine(28, 136, 264, Rule);
    if (view.presetName[0]) {
        drawPresetName(view.presetName);
    } else {
        text(view.presetIndex < 0 ? "A aguardar o estado do Nano" : "Nome por receber",
             28, 158, TL_DATUM, 1, Quiet, Panel);
    }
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
    identify();
}

void test() {
    tft.fillScreen(TFT_BLACK);
    tft.drawRect(0, 0, 320, 240, White);
    tft.drawRect(8, 8, 304, 224, Quiet);
    text(Driver, Center, 33, TC_DATUM, 3, White, TFT_BLACK);
    constexpr uint16_t colors[] = {TFT_RED, TFT_GREEN, TFT_BLUE, TFT_WHITE};
    for (int i = 0; i < 4; ++i) tft.fillRect(26 + i * 69, 92, 61, 58, colors[i]);
    text("320 x 240", Center, 195, MC_DATUM, 2, White, TFT_BLACK);
    testUntil = millis() + 5000;
    redraw = true;
    Serial.println("LCD padrão de teste desenhado (5 s)");
}

void render(const View& view) {
    if (testUntil && int32_t(millis() - testUntil) < 0) return;
    testUntil = 0;
    const Page page = !view.connected ? Page::Connection : view.tuner ? Page::Tuner : Page::Performance;
    redraw |= lastPage != page;
    if (redraw) {
        tft.fillScreen(Background);
        lastPage = page;
    }
    if (redraw || strcmp(lastLink, view.link)) {
        header(view);
        strlcpy(lastLink, view.link, sizeof(lastLink));
    }
    if (page == Page::Connection) {
        if (redraw) {
            displayText("Nano Cortex", Center, 111, MC_DATUM, 1, White);
            text("A aguardar ligacao Bluetooth", Center, 154, MC_DATUM, 1, Quiet);
        }
    } else if (page == Page::Performance) {
        if (redraw) text("PERFORMANCE", 16, 51, TL_DATUM, 1, Quiet);
        if (redraw || lastPresetIndex != view.presetIndex || strcmp(lastPreset, view.presetName)) {
            performance(view);
            lastPresetIndex = view.presetIndex;
            strlcpy(lastPreset, view.presetName, sizeof(lastPreset));
        }
    } else {
        char note[16] = "-", cents[24] = "SEM SINAL", hz[24] = "REF  -- Hz", mute[24] = "MUTE  --";
        if (view.valid) {
            glyphs(view.note, note, sizeof(note));
            snprintf(cents, sizeof(cents), "%+.1f ct", view.cents);
        }
        if (view.hz > 0) snprintf(hz, sizeof(hz), "REF  %.1f Hz", view.hz);
        if (view.muted >= 0) snprintf(mute, sizeof(mute), "MUTE  %s", view.muted ? "ON" : "OFF");
        const int needle = view.valid ? 24 + lroundf((constrain(view.cents, -50.0f, 50.0f) + 50) * 2.72f) : -1;
        const bool centered = view.valid && view.centered;

        if (redraw) {
            text("AFINADOR", 16, 51, TL_DATUM, 1, Quiet);
            text("-50", 24, 195, TL_DATUM, 1, Quiet);
            text("0", Center, 195, TC_DATUM, 1, Quiet);
            text("+50", 296, 195, TR_DATUM, 1, Quiet);
        }
        if (redraw || strcmp(lastNote, note)) {
            tft.fillRect(0, 63, 320, 65, Background);
            displayText(note, Center, 95, MC_DATUM, strlen(note) <= 3 ? 2 : 1,
                        view.valid ? White : Quiet);
            strlcpy(lastNote, note, sizeof(lastNote));
        }
        if (redraw || strcmp(lastCents, cents)) {
            tft.fillRect(0, 132, 320, 17, Background);
            text(cents, Center, 140, MC_DATUM, view.valid ? 2 : 1, view.valid ? White : Quiet);
            strlcpy(lastCents, cents, sizeof(lastCents));
        }
        if (redraw || needle != lastNeedle || centered != lastCentered) {
            meter(needle, centered);
            lastNeedle = needle;
            lastCentered = centered;
        }
        if (redraw || strcmp(lastHz, hz) || strcmp(lastMute, mute)) {
            tft.fillRect(0, 213, 320, 27, Panel);
            tft.drawFastHLine(0, 213, 320, Rule);
            text(hz, 16, 223, TL_DATUM, 1, Quiet, Panel);
            text(mute, 304, 223, TR_DATUM, 1, view.muted == 1 ? White : Quiet, Panel);
            strlcpy(lastHz, hz, sizeof(lastHz));
            strlcpy(lastMute, mute, sizeof(lastMute));
        }
    }
    redraw = false;
}

}
