#pragma once

#include <Arduino.h>

struct View {
    const char* link;
    bool connected;
    bool tuner;
    int presetIndex;
    const char* presetName;
    bool valid;
    const char* note;
    float cents;
    bool centered;
    float hz;
    int8_t muted;
};

namespace screen {
void begin();
void render(const View& view);
void test();
void identify();
}
