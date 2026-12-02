#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

namespace tuner {

inline bool usable(const char* note, float cents) {
    if (!std::isfinite(cents) || note[0] < 'A' || note[0] > 'G') return false;
    return !note[1] || !std::strcmp(note + 1, "#") || !std::strcmp(note + 1, "\xe2\x99\xaf");
}

struct Display {
    float needle = 0, phase = 0;
    uint32_t previous = 0;
    char note[16] = {};

    void tick(uint32_t now, const char* received, float cents, bool valid,
              bool centered, uint8_t smoothing, float speed) {
        const auto elapsed = now - previous;
        previous = now;
        if (!valid) { note[0] = 0; needle = 0; return; }
        if (std::strcmp(note, received)) {
            std::strncpy(note, received, sizeof(note) - 1);
            needle = cents;
        } else {
            const float coefficient = smoothing == 0 ? 1 : float(elapsed) / (elapsed + smoothing * 18);
            needle += (cents - needle) * coefficient;
        }
        if (!centered && elapsed < 200) {
            phase = fmodf(phase + elapsed * cents * speed * 0.000002f, 1.0f);
            if (phase < 0) phase += 1;
        }
    }
};

}
