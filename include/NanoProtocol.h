#pragma once

#include <cstddef>
#include <cstdint>

namespace nano {

constexpr uint16_t Services[] = {0xA002, 0xA003};
constexpr uint16_t WriteCharacteristic = 0xC304;
constexpr uint16_t NotifyCharacteristic = 0xC305;
constexpr uint32_t StateRequest = 1;
constexpr uint32_t StateResponse = 2;
constexpr uint32_t PresetChange = 29;
constexpr uint32_t PresetAck = 30;
constexpr uint32_t TunerMode = 127;
constexpr uint32_t TunerMetering = 128;
constexpr size_t PresetCount = 64;
constexpr size_t PresetNameSize = 65;

struct Event {
    uint32_t type = 0;
    uint32_t receivedAt = 0;
    int8_t mode = -1;
    int8_t live = -1;
    int8_t muted = -1;
    int8_t deviationValid = -1;
    bool centered = false;
    bool valid = false;
    float hz = 0;
    float cents = 0;
    uint8_t presetIndex = 0;
    char presetName[PresetNameSize] = {};
    char note[16] = {};
    uint8_t sample[48] = {};
    size_t bodyLength = 0;
};

using PresetNames = char[PresetCount][PresetNameSize];

class Receiver {
public:
    bool ingest(const uint8_t* packet, size_t length, uint32_t now, Event& event);
    void reset();

private:
    // The full state response includes names and can reach 18 KiB upstream.
    uint8_t buffer_[24 * 1024];
    PresetNames names_ = {};
    size_t used_ = 0;
    bool active_ = false;
    bool oversized_ = false;
    uint32_t updatedAt_ = 0;
};

// Small client messages fit in the default ATT payload (20 bytes).
constexpr size_t MaxCommand = 20;
size_t encodeFrame(uint32_t type, const uint8_t* payload, size_t length,
                   uint8_t (&output)[MaxCommand]);
bool parse(uint32_t type, const uint8_t* payload, size_t length, Event& event,
           PresetNames* names = nullptr);

}
