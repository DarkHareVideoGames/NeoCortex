// Adapted from Dominik Schmidt's nano_state.c and Nano Cortex Editor, MIT.
#include "Commands.h"
#include <cmath>
#include <cstring>

namespace command {
namespace {
size_t varint(unsigned value, uint8_t* out) {
    size_t i = 0;
    while (value > 127) {
        out[i++] = (value & 127) | 128;
        value >>= 7;
    }
    out[i++] = value;
    return i;
}
}

size_t preset(uint8_t index, const int8_t (&assignments)[4], uint8_t* out) {
    out[0] = 0x18; out[1] = 0;
    out[2] = 0x20; out[3] = index;
    size_t n = 4;
    int slot = 4;
    for (unsigned i = 0; i < 4; ++i) {
        out[n++] = (5 + i) << 3;
        // int32 -1 means leave the footswitch assignment intact.
        memset(out + n, 0xff, 9);
        n += 9;
        out[n++] = 1;
        if (assignments[i] == index && slot == 4) slot = i;
    }
    out[n++] = 0x48; out[n++] = slot;
    return n;
}

size_t assignments(uint8_t current, const int8_t (&slots)[4], int active, uint8_t* out) {
    if (current >= 64) return 0;
    for (auto slot : slots) if (slot < 0 || slot >= 64) return 0;
    out[0] = 0x18; out[1] = 0;
    out[2] = 0x20; out[3] = current;
    for (unsigned i = 0; i < 4; ++i) {
        out[4 + i * 2] = (5 + i) << 3;
        out[5 + i * 2] = slots[i];
    }
    out[12] = 0x48;
    out[13] = active >= 0 && active < 4 && slots[active] == current ? active : 4;
    return 14;
}

size_t name(uint8_t index, const char* value, bool rename, uint8_t* out) {
    const size_t length = strlen(value);
    if (length < 4 || length > 64 || index >= 64) return 0;
    out[0] = 0x08; out[1] = 1;
    out[2] = 0x18; out[3] = index;
    out[4] = rename ? 0x22 : 0x2a; out[5] = length;
    memcpy(out + 6, value, length);
    return length + 6;
}

size_t tuner(bool on, float hz, bool muted, uint8_t* out) {
    out[0] = 0x20; out[1] = on;
    if (!on) return 2;
    out[2] = 0x2d;
    memcpy(out + 3, &hz, sizeof(hz));
    out[7] = 0x30; out[8] = 1;
    out[9] = 0x38; out[10] = muted;
    return 11;
}

size_t effect(unsigned slot, uint32_t model, uint8_t* out) {
    // FxTypeValue { 3: slot, 4: model type }, from the MIT-licensed Nano Cortex controller.
    out[0] = 0x18; out[1] = slot;
    out[2] = 0x20;
    return 3 + varint(model, out + 3);
}

size_t parameter(unsigned slot, unsigned index, float value, uint8_t* out) {
    if (slot == 2) {
        const unsigned id = index == 5 ? 10 : index;
        out[0] = 0x18; out[1] = id; out[2] = 0x20;
        size_t n = 3 + varint(lroundf(value * 255), out + 3);
        out[n++] = 0x28; out[n++] = 0;
        return n;
    }
    if (slot == 3) {
        out[0] = ((5 + index) << 3) | 5;
        memcpy(out + 1, &value, sizeof(value));
        return 5;
    }
    const unsigned fx = slot < 2 ? slot : slot - 2;
    out[0] = 8; out[1] = 1; out[2] = 0x18; out[3] = fx;
    out[4] = 0x20; out[5] = index; out[6] = 0x2d;
    memcpy(out + 7, &value, sizeof(value));
    return 11;
}

}
