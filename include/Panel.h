#pragma once

#include <Arduino.h>
#include "DeviceIdentity.h"

namespace panel {

enum class Page : uint8_t { Performance, Tuner, Browser, Signal, Parameters, Save, Settings, Calibrate, Name, Confirm, Bluetooth, Alias, Menu, Selection, Footswitches, TunerStrobe, TunerDigital, TunerSettings, DisplaySettings, SystemSettings, PerformanceSettings, PowerSettings };
enum class SaveState : uint8_t { Clean, Dirty, Writing, Saved, Error };
enum class State : uint8_t { Unknown, Empty, Off, On };

struct Slot {
    const char* name = nullptr;
    State state = State::Unknown;
    const char* art = "generic";
};

struct Parameter {
    const char* label = nullptr;
    const char* number = nullptr;
    float position = 0;
};

struct Point {
    int16_t x;
    int16_t y;
};

struct View {
    Page page = Page::Performance;
    const char* link = "";
    bool connected = false;
    bool locked = true;
    bool modified = false;
    int preset = -1;
    const char* name = "";
    uint8_t bank = 0; // Legacy Designer binding
    int8_t assignments[4] = {-1,-1,-1,-1};
    int8_t assignmentTarget = -1;
    bool fourPresetMode = false;
    bool assignmentsKnown = false;
    int8_t footswitch = -1; // 1A, 1B, 2A, 2B
    int8_t presetSwitchColor = -1; // Assignment used to tint the loaded preset number
    SaveState save = SaveState::Clean;
    uint32_t now = 0;
    bool saveOptions = false;
    const char* choices[5] = {};
    const char* capture = "";
    const char* ir = "";
    Slot slots[7];
    bool tunerValid = false;
    uint8_t tunerDisplay = 0;
    uint8_t tunerFlags = 15;
    uint8_t tunerSmoothing = 0;
    uint8_t tunerSpeed = 5;
    uint16_t tunerTimeout = 750;
    float tunerTolerance = 2;
    float visualCents = 0;
    float strobePhase = 0;
    uint16_t tunerNormal = 0xdefb, tunerGreen = 0x8672, tunerRed = 0xb945;
    int8_t editSlot = -1;
    uint8_t parameterKinds[6] = {};
    uint8_t tunerColorIndex = 0;

    const char* note = "";
    float cents = 0;
    bool centered = false;
    float hz = 0;
    int8_t muted = -1;
    const char (*names)[65] = nullptr;
    bool namesKnown = false;
    uint8_t firstPreset = 0;
    const char* heading = "";
    Parameter params[6];
    uint8_t firstParam = 0;
    uint8_t paramCount = 0;
    const char* message = "";
    const char* confirmTitle = "";
    const char* pendingName = "";
    uint8_t brightness = 85;
    uint8_t calibrationStep = 0;
    const device::View* bluetooth = nullptr;
    device::Address selected;
    uint8_t firstDevice = 0;
    bool touching = false;
    Point touchStart{}, touchNow{};
};

struct Rect {
    int16_t x, y, w, h;
    bool contains(Point p) const {
        return p.x >= x && p.y >= y && p.x < x + w && p.y < y + h;
    }
};

inline Rect footer(unsigned column) { return {int16_t(8 + 77 * column), 204, 73, 31}; }
inline Rect listRow(unsigned row) { return {10, int16_t(66 + 27 * row), 300, 25}; }
inline Rect signalSlot(unsigned slot) { return {int16_t(9 + 43 * slot), 146, 41, 40}; }
inline Rect chainRow(unsigned slot) { return {10, int16_t(64 + 19 * slot), 300, 18}; }
inline Rect deviceRow(unsigned row) { return {10, int16_t(82 + 24 * row), 300, 23}; }
inline Rect bluetoothAction(unsigned row, unsigned col) {
    return {int16_t(10 + 101 * col), int16_t(155 + 24 * row), 98, 22};
}
inline Point corner(unsigned step) {
    return {int16_t(step & 1 ? 295 : 24), int16_t(step & 2 ? 214 : 59)};
}
inline Rect key(unsigned i) {
    return {int16_t(9 + 30 * (i % 10)), int16_t(84 + 26 * (i / 10)), 28, 24};
}
constexpr char Keys[] = "1234567890QWERTYUIOP-ASDFGHJKL ZXCVBNM._";

void begin();
void render(const View& view);
void brightness(uint8_t percent);
void identify();

}
