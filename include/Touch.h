#pragma once
#include "Panel.h"

namespace touch {
struct Calibration {
    int16_t xLeft, xRight, yTop, yBottom;
    bool swapped;
};
void begin();
bool sample(panel::Point& raw);
panel::Point toScreen(panel::Point raw, const Calibration& calibration);
bool calibrate(const panel::Point (&points)[4], Calibration& calibration);
}
