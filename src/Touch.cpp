#include "Touch.h"

#include <SPI.h>
#include <cstdlib>

namespace touch {
namespace {
SPIClass spi(VSPI);
constexpr int Cs = 33;
constexpr int Irq = 36;

uint16_t measure(uint8_t command) {
    spi.transfer(command);
    return spi.transfer16(0) >> 3 & 0x0fff;
}
}

void begin() {
    pinMode(Cs, OUTPUT);
    digitalWrite(Cs, HIGH);
    pinMode(Irq, INPUT);
    // The CYD connects XPT2046 to its own bus, separate from the TFT on HSPI.
    spi.begin(25, 39, 32, Cs);
}

bool sample(panel::Point& raw) {
    if (digitalRead(Irq)) return false;
    spi.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
    digitalWrite(Cs, LOW);
    measure(0xd0);
    uint16_t x = measure(0xd0);
    uint16_t y = measure(0x90);
    x = (x + measure(0xd0)) / 2;
    y = (y + measure(0x90)) / 2;
    digitalWrite(Cs, HIGH);
    spi.endTransaction();
    if (x < 100 || y < 100 || x > 4000 || y > 4000) return false;
    raw = {int16_t(x), int16_t(y)};
    return true;
}

panel::Point toScreen(panel::Point raw, const Calibration& c) {
    const int x = c.swapped ? raw.y : raw.x;
    const int y = c.swapped ? raw.x : raw.y;
    return {
        int16_t(constrain(map(x, c.xLeft, c.xRight, 24, 295), 0, 319)),
        int16_t(constrain(map(y, c.yTop, c.yBottom, 59, 214), 0, 239))
    };
}

bool calibrate(const panel::Point (&p)[4], Calibration& c) {
    const int horizontalX = (p[1].x + p[3].x - p[0].x - p[2].x) / 2;
    const int horizontalY = (p[1].y + p[3].y - p[0].y - p[2].y) / 2;
    const bool swapped = abs(horizontalY) > abs(horizontalX);
    if (abs(swapped ? horizontalY : horizontalX) < 1600) return false;
    const auto x = [swapped](panel::Point v) { return swapped ? v.y : v.x; };
    const auto y = [swapped](panel::Point v) { return swapped ? v.x : v.y; };
    Calibration result{int16_t((x(p[0]) + x(p[2])) / 2), int16_t((x(p[1]) + x(p[3])) / 2),
                       int16_t((y(p[0]) + y(p[1])) / 2), int16_t((y(p[2]) + y(p[3])) / 2), swapped};
    if (abs(result.yBottom - result.yTop) < 1200) return false;
    c = result;
    return true;
}
}
