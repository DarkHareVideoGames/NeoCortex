#pragma once
#include <cstddef>
#include <cstdint>
namespace command {
size_t preset(uint8_t index, const int8_t (&assignments)[4], uint8_t* out);
size_t name(uint8_t index, const char* value, bool rename, uint8_t* out);
size_t tuner(bool on, float hz, bool muted, uint8_t* out);
size_t parameter(unsigned slot, unsigned index, float value, uint8_t* out);
}
