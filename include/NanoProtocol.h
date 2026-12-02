#pragma once

#include <cstddef>
#include <cstdint>

namespace nano {

constexpr uint16_t Services[] = {0xA002, 0xA003};
constexpr uint16_t WriteCharacteristic = 0xC304;
constexpr uint16_t NotifyCharacteristic = 0xC305;
constexpr uint32_t StateRequest = 1;
constexpr uint32_t StateResponse = 2;
constexpr uint32_t SavePreset = 3;
constexpr uint32_t Value = 26;
constexpr uint32_t Selector = 28;
constexpr uint32_t PresetChange = 29;
constexpr uint32_t PresetAck = 30;
constexpr uint32_t Bypass = 31;
constexpr uint32_t CabSetting = 94;
constexpr uint32_t CabRead = 95;
constexpr uint32_t CabResponse = 96;
constexpr uint32_t FxValue = 99;
constexpr uint32_t Rename = 111;
constexpr uint32_t RenameResponse = 112;
constexpr uint32_t DirtyChanged = 115;
constexpr uint32_t TunerMode = 127;
constexpr uint32_t TunerMetering = 128;
constexpr uint32_t FxType = 136;
constexpr uint32_t FxRead = 137;
constexpr uint32_t FxResponse = 138;
constexpr size_t PresetCount = 64;
constexpr size_t PresetNameSize = 65;
constexpr size_t MaxParameters = 24;
constexpr size_t FxCount = 5;
constexpr size_t CaptureCount = 25;
constexpr size_t CabinetCount = 5;

struct PresetDetails {
    uint32_t models[FxCount] = {};
    uint8_t enabled = 0;
    bool bypassKnown = false;
    bool dirty = false;
    uint8_t bank = 0;
    uint8_t capture = 0;
    uint8_t cabinet = 0;
    bool fourPresetMode = false;
    uint8_t controls[6] = {};
    int8_t assignments[4] = {-1, -1, -1, -1};
    char captureName[PresetNameSize] = {};
    char cabinetName[PresetNameSize] = {};
};

struct Event {
    uint32_t type = 0;
    uint32_t receivedAt = 0;
    unsigned presetEpoch = 0;
    int8_t mode = -1;
    int8_t live = -1;
    int8_t muted = -1;
    int8_t deviationValid = -1;
    bool centered = false;
    bool centeredKnown = false;
    bool centsKnown = false;
    int8_t selector = -1;
    uint8_t selectorValue = 0;
    bool valid = false;
    float hz = 0;
    float cents = 0;
    uint8_t presetIndex = 0;
    bool hasNames = false;
    bool hasSlotNames = false;
    int8_t footswitch = -1;
    bool footswitchKnown = false;
    bool ok = false;
    int8_t slot = -1;
    uint8_t count = 0;
    float parameters[MaxParameters] = {};
    PresetDetails details;
    char presetName[PresetNameSize] = {};
    char note[16] = {};
    uint8_t sample[48] = {};
    size_t bodyLength = 0;
};

using PresetNames = char[PresetCount][PresetNameSize];

struct Catalogue {
    PresetNames presets;
    char captures[CaptureCount][PresetNameSize];
    char cabinets[CabinetCount][PresetNameSize];
};

class Receiver {
public:
    bool ingest(const uint8_t* packet, size_t length, uint32_t now, Event& event);
    void reset();
    const Catalogue& catalogue() const { return names_; }

private:
    // The full state response includes names and can reach 18 KiB upstream.
    uint8_t buffer_[24 * 1024];
    Catalogue names_{};
    size_t used_ = 0;
    bool active_ = false;
    bool oversized_ = false;
    uint32_t updatedAt_ = 0;
};

constexpr size_t MaxCommand = 80;
size_t encodeFrame(uint32_t type, const uint8_t* payload, size_t length,
                   uint8_t (&output)[MaxCommand]);
bool parse(uint32_t type, const uint8_t* payload, size_t length, Event& event,
           Catalogue* names = nullptr);

}
