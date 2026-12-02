#include <Arduino.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <cmath>
#include <cstring>
#include <strings.h>

#include "Commands.h"
#include "Panel.h"
#include "generated/DesignerLayout.h"
#include "Touch.h"
#include "TunerDisplay.h"
#include "LiveResource.h"
#include "Transport.h"
#include "fx_models.h"

namespace {

using panel::Page;
using panel::Point;
using panel::Rect;
using transport::Access;
using transport::DeviceAction;

constexpr uint32_t SliderIntervalMs = 60;
constexpr uint32_t RequestTimeoutMs = 8000;
constexpr const char* Version = "0.4";

const char* captureLabels[] = {"Gain", "Level", "Bass", "Mid", "Treble", "Capture Volume"};
const char* cabinetLabels[] = {"Output", "High Pass", "Low Pass"};

Preferences prefs;
touch::Calibration calibration;
Point calibrationPoints[4];
uint8_t calibrationStep;
bool calibrated, prefsReady;
device::View bluetooth;
device::Address selectedDevice;
char aliasDraft[device::AliasSize];
uint8_t firstDevice;
bool stageLock = true;
uint8_t brightness = 85;
Page page = Page::Performance;
Page browserReturn = Page::Performance;
Page editorReturn = Page::Performance;
Page saveReturn = Page::Performance;
bool renameOptions;
int selectionSlot = -1;
uint8_t firstChoice;

bool connected, modeKnown, tunerMode;
bool pairingOnboarding;
uint32_t pairingScanAt;
unsigned linkGeneration, count127, count128, count29, count2;
bool trace;
nano::Event pitch;
tuner::Display tunerDisplay;
struct TunerPrefs {
    uint8_t version = 1, mode = 0, flags = 15, smoothing = 0, speed = 5, tolerance = 20;
    uint8_t colors[3] = {0, 0, 0};
    uint16_t timeout = 750;
} tunerPrefs;
constexpr uint16_t tunerColors[3][4] = {
    {0xdefb, 0xffff, 0xeec8, 0x9dff},
    {0x8672, 0x07e0, 0x7fff, 0xfee8},
    {0xb945, 0xf945, 0xfb24, 0xa2fb}
};
uint32_t tunerFrameAt, tunerFrames, tunerPaintMax;
uint32_t tunerPeriod, tunerLatencyMax;
float referenceHz;
int8_t muted = -1;
int preset = -1;
nano::PresetDetails details;
bool detailsKnown, namesKnown;
uint8_t lastCapture, lastCabinet;
uint32_t selectorChangedAt;
bool selectorAwaiting[2];
int8_t selectorBank, selectorCapture, selectorCabinet;
char resourceLabels[2][26];

int captureIndex(const nano::PresetDetails& d) {
    return d.capture && d.bank ? (d.bank - 1) * 5 + d.capture : 0;
}

nano::Catalogue catalogue;
auto& names = catalogue.presets;
int8_t activeFootswitch = -1;
struct FootswitchCache {
    uint8_t version = 1;
    int8_t slot = -1;
    int8_t preset = -1;
    device::Address identity;
} footswitchCache;
unsigned activeEpoch;
struct {
    int preset = -1;
    device::Address identity;
    bool modified = false;
    bool error = false;
} interrupted;
uint32_t savedAt;
bool recentlySaved;
nano::PresetDetails baseline;
bool baselineKnown;
bool onlyReversibleEdits;
bool localEditsSeen;
bool locallyRestored;
bool saveWasModified;
uint32_t localEditAt;
uint32_t editedParameterSlots;
bool presetMutationPending;
unsigned detailsRevision;
unsigned writeAfterRevision;
int pendingSlot = -1;
int reopenAfterSelection = -1;
int pendingValue;
uint32_t mutationDeadline;

uint32_t stateDue, stateDeadline, stateAskedAt, lastPhysicalPresetAt;
unsigned stateAskedEpoch;
bool stateFull;
uint8_t initialRetries;
int8_t loadTarget = -1;
uint8_t firstPreset;

enum class Operation : uint8_t { None, Save, Copy, Rename, Load, Discard, Assign };
enum class Phase : uint8_t { Idle, Confirm, Writing, Verifying };
Operation operation = Operation::None;
Phase phase = Phase::Idle;
int8_t target = -1, source = -1;
uint16_t activeToken, tokenCounter;
uint32_t operationDeadline, operationWrittenAt;
bool renameAccepted;
int assignmentTarget = -1;
int8_t wantedAssignments[4];
bool assignmentPreflight;
char pendingName[nano::PresetNameSize];
const char* message = "";

int editSlot = -1;
int editPreset = -1;
float values[nano::MaxParameters], originals[nano::MaxParameters];
uint8_t valueCount, firstParam;
uint32_t changedParams, sliderPending, sliderAt, parameterDeadline;
bool reverting;
uint16_t parameterToken;
int parameterRequestSlot = -1;
uint32_t parameterReadAt, parameterVerifyAt;
bool parameterVerification;
int verificationSlot = -1;
struct ParameterBaseline {
    float values[nano::MaxParameters] = {};
    uint8_t count = 0;
} parameterBaselines[7];
uint16_t tunerToken;
bool requestedTunerMode;
uint32_t lastTunerModeAt, tunerAskedAt;

bool touchDown;
Point touchStart{}, touchLast{}, rawLast{};
uint32_t downAt, lastContact, lastFrame;
bool touchDragged, touchConsumed, displaySleeping;
int16_t knobLastY;
float knobTravel;
Page touchPage;
int touchPreset;
unsigned touchEpoch;

bool allowUser() { return connected && !stageLock; }

uint16_t nextToken() {
    if (++tokenCounter == 0) ++tokenCounter;
    return tokenCounter;
}

int fxIndex(int slot) { return slot < 2 ? slot : slot - 2; }

const nano_fx_model_t* modelById(uint32_t id) {
    for (unsigned i = 0; id && i < NANO_FX_MODEL_COUNT; ++i) {
        if (NANO_FX_MODELS[i].type == id) return &NANO_FX_MODELS[i];
    }
    return nullptr;
}

const nano_fx_model_t* modelFor(int slot) {
    if (slot < 0 || slot == 2 || slot == 3 || slot > 6) return nullptr;
    return modelById(details.models[fxIndex(slot)]);
}

const char* modelArt(const nano_fx_model_t* model) {
    if (!model) return "generic";
    switch (model->icon) {
        case NANO_ICON_OVERDRIVE: case NANO_ICON_BASS_OVERDRIVE:
            if (model->type == 23 || model->type == 3007) return "boost";
            if (model->type == 4) return "distortion";
            return "overdrive";
        case NANO_ICON_FUZZ: return "fuzz";
        case NANO_ICON_COMPRESSOR: return "compressor";
        case NANO_ICON_EQUALIZER: return "eq";
        case NANO_ICON_FILTER: return "filter";
        case NANO_ICON_WAH: return "wah";
        case NANO_ICON_UTILITY: return "utility";
        case NANO_ICON_GATE: return "gate";
        case NANO_ICON_DOUBLER: return "doubler";
        case NANO_ICON_PITCH: return "pitch";
        case NANO_ICON_DELAY: return "delay";
        case NANO_ICON_REVERB: return "reverb";
        case NANO_ICON_MODULATION:
            switch (model->type) {
                case 7021: return "flanger";
                case 7028: case 7029: return "phaser";
                case 7004: return "tremolo";
                default: return "chorus";
            }
        default: return "generic";
    }
}

bool sameInterruptedPreset() {
    return preset >= 0 && interrupted.preset == preset &&
           device::sameStable(bluetooth.saved.identity, interrupted.identity);
}

bool modified() {
    return (details.dirty && !locallyRestored) || (sameInterruptedPreset() && interrupted.modified);
}

bool matchesBaseline(const nano::PresetDetails& state) {
    return baselineKnown && state.bypassKnown && state.enabled == baseline.enabled &&
           state.capture == baseline.capture && (!state.capture || state.bank == baseline.bank) &&
           state.cabinet == baseline.cabinet &&
           !strcmp(state.captureName, baseline.captureName) && !strcmp(state.cabinetName, baseline.cabinetName) &&
           !memcmp(state.models, baseline.models, sizeof(state.models)) &&
           !memcmp(state.controls, baseline.controls, sizeof(state.controls));
}

void retainChanges(bool error) {
    if (preset < 0 || !device::stable(bluetooth.saved.identity)) return;
    if (!sameInterruptedPreset()) interrupted = {};
    interrupted.preset = preset;
    interrupted.identity = bluetooth.saved.identity;
    interrupted.modified |= modified() || saveWasModified;
    interrupted.error |= error;
}

int resolvedFootswitch() {
    if (!connected || !detailsKnown) return -1;
    if (activeFootswitch >= 0 && activeFootswitch < 4 &&
        (details.fourPresetMode || activeFootswitch % 2 == 0) &&
        details.assignments[activeFootswitch] == preset) return activeFootswitch;
    return -1;
}

int presetSwitchColor() {
    if (!connected || !detailsKnown || preset < 0) return -1;
    const int active = resolvedFootswitch();
    if (active >= 0) return active;
    if (footswitchCache.version == 1 && footswitchCache.preset == preset &&
        footswitchCache.slot >= 0 && footswitchCache.slot < 4 &&
        (details.fourPresetMode || footswitchCache.slot % 2 == 0) &&
        device::stable(bluetooth.saved.identity) &&
        device::sameStable(footswitchCache.identity, bluetooth.saved.identity) &&
        details.assignments[footswitchCache.slot] == preset) return footswitchCache.slot;
    int colorState = -1;
    int representative = -1;
    for (int i = 0; i < 4; ++i) {
        if (!details.fourPresetMode && i % 2) continue;
        if (details.assignments[i] != preset) continue;
        const int candidateColor = i % 2;
        if (colorState >= 0 && colorState != candidateColor) return -1;
        colorState = candidateColor;
        representative = i;
    }
    if (colorState < 0) return -1;
    return representative;
}

const char* slotName(int slot) {
    if (slot == 2) return details.captureName[0] ? details.captureName : "Capture";
    if (slot == 3) return details.cabinetName[0] ? details.cabinetName : "Cabinet";
    const auto* model = modelFor(slot);
    return model ? model->name : detailsKnown && details.models[fxIndex(slot)] ? "FX ?" : "";
}

panel::State slotState(int slot) {
    using State = panel::State;
    if (!detailsKnown) return State::Unknown;
    if (slot == 2) {
        if (details.capture) return State::On;
        return details.captureName[0] || lastCapture ? State::Off : State::Empty;
    }
    if (slot == 3) {
        if (details.cabinet) return State::On;
        return details.cabinetName[0] || lastCabinet ? State::Off : State::Empty;
    }
    const int fx = fxIndex(slot);
    if (!details.bypassKnown) return State::Unknown;
    if (!details.models[fx]) return State::Empty;
    return details.enabled & (1u << fx) ? State::On : State::Off;
}

void scheduleState(bool full = false, uint32_t delayMs = 180) {
    stateFull |= full;
    stateDue = millis() + delayMs;
}

void pollState() {
    if (stateDeadline && int32_t(millis() - stateDeadline) >= 0) {
        stateDeadline = 0;
        Serial.println("RX 2 timeout");
        if (phase != Phase::Verifying && preset < 0 && initialRetries++ < 1) scheduleState(true);
    }
    if (!connected || !stateDue || stateDeadline || int32_t(millis() - stateDue) < 0) return;
    const uint8_t request[] = {0x08, 0x03, 0x18, 1, 0x20, 1, 0x28, 1};
    if (!transport::send(nano::StateRequest, request, stateFull ? 2 : sizeof(request), Access::Read)) return;
    stateAskedAt = millis();
    stateAskedEpoch = activeEpoch;
    stateDue = 0;
    stateFull = false;
    stateDeadline = millis() + RequestTimeoutMs;
}

void abandonEditor() {
    editSlot = editPreset = -1;
    values[0] = 0;
    valueCount = 0;
    changedParams = sliderPending = 0;
    reverting = false;
    verificationSlot = -1;
    // Keep an outstanding read associated with its original slot until it answers or times out.
}

void updatePreset(int index) {
    if (index == preset) return;
    preset = index;
    detailsKnown = false;
    activeFootswitch = -1;
    baselineKnown = onlyReversibleEdits = localEditsSeen = locallyRestored = false;
    editedParameterSlots = 0;
    for (auto& parameters : parameterBaselines) parameters.count = 0;
    presetMutationPending = false;
    reopenAfterSelection = -1;
    recentlySaved = false;
    details = {};
    lastCapture = lastCabinet = 0;
    selectorChangedAt = 0;
    selectorAwaiting[0] = selectorAwaiting[1] = false;
    abandonEditor();
    if (page == Page::Parameters || page == Page::Selection || page == Page::Name || page == Page::Confirm) page = Page::Performance;
    if (phase == Phase::Idle && (operation == Operation::Copy || operation == Operation::Rename)) {
        operation = Operation::None;
        page = Page::Performance;
    }
}

void finish(Operation op, const char* result, bool confirmed = false) {
    if (op == Operation::Save || op == Operation::Copy || op == Operation::Discard) {
        if (confirmed) {
            if (op != Operation::Copy && sameInterruptedPreset()) interrupted = {};
            if (op != Operation::Discard) {
                recentlySaved = true;
                savedAt = millis();
            }
        } else if (preset == source) {
            retainChanges(true);
        }
    }
    saveWasModified = false;
    operation = Operation::None;
    phase = Phase::Idle;
    message = result;
    if (op == Operation::Assign) {
        assignmentTarget = -1;
        assignmentPreflight = false;
        page = Page::Footswitches;
    } else page = op == Operation::Load || confirmed ? Page::Performance : Page::Save;
    Serial.println(result);
}

bool readParameters(int slot, bool verification);
void openEditor(int slot);

bool writeAssignment() {
    if (!allowUser() || preset != source || !detailsKnown || modified() ||
        assignmentTarget < 0 || (!details.fourPresetMode && assignmentTarget % 2)) return false;
    memcpy(wantedAssignments, details.assignments, sizeof(wantedAssignments));
    if (wantedAssignments[assignmentTarget] == target) return false;
    wantedAssignments[assignmentTarget] = target;
    uint8_t payload[14];
    const auto size = command::assignments(preset, wantedAssignments, resolvedFootswitch(), payload);
    activeToken = nextToken();
    return size && transport::send(nano::PresetChange, payload, size, Access::User, activeToken);
}

void adoptState(const nano::Event& e) {
    ++count2;
    const bool requested = stateDeadline != 0;
    if (requested) stateDeadline = 0;
    const bool expected = requested && (e.presetEpoch == stateAskedEpoch ||
        (!stateAskedEpoch && preset < 0)) && (!lastPhysicalPresetAt ||
        int32_t(stateAskedAt - lastPhysicalPresetAt) >= 0);
    if (requested && !expected && lastPhysicalPresetAt) return;
    if (detailsKnown && e.presetEpoch != activeEpoch) return;
    if (e.hz >= 400 && e.hz <= 480) referenceHz = e.hz;
    muted = e.muted;
    // An older reply can arrive after a physical or pending preset change.
    const bool current = (loadTarget < 0 || e.presetIndex == loadTarget) &&
        (!lastPhysicalPresetAt || e.presetIndex == preset ||
         (expected && int32_t(stateAskedAt - lastPhysicalPresetAt) >= 0));
    if (current) {
        activeEpoch = e.presetEpoch;
        transport::setUserContext(e.presetEpoch);
        updatePreset(e.presetIndex);
        auto received = e.details;
        if (!received.bypassKnown && detailsKnown) {
            received.bypassKnown = details.bypassKnown;
            received.enabled = details.enabled;
            memcpy(received.models, details.models, sizeof(received.models));
        }
        const int cap = captureIndex(received), cab = received.cabinet;
        if (detailsKnown && !expected && (cap != captureIndex(details) || cab != details.cabinet)) {
            scheduleState(false, 220);
            return;
        }
        // Current selectors are the live identity. Nested resource names can still describe
        // the saved preset, especially immediately after a physical selector change.
        if (selectorChangedAt && (!expected || int32_t(stateAskedAt - selectorChangedAt) < 0)) {
            scheduleState(false, 220);
            return;
        }
        if (selectorAwaiting[0] && (received.bank != selectorBank || received.capture != selectorCapture) &&
            millis() - selectorChangedAt < 1600) { scheduleState(false, 200); return; }
        if (selectorAwaiting[1] && received.cabinet != selectorCabinet &&
            millis() - selectorChangedAt < 1600) { scheduleState(false, 200); return; }
        selectorChangedAt = 0;
        selectorAwaiting[0] = selectorAwaiting[1] = false;
        nano::resolveResourceName(received.captureName, sizeof(received.captureName), cap ? catalogue.captures[cap-1] : "",
                     details.captureName, detailsKnown && cap != captureIndex(details) && cap != lastCapture, cap > 0);
        nano::resolveResourceName(received.cabinetName, sizeof(received.cabinetName), cab ? catalogue.cabinets[cab-1] : "",
                     details.cabinetName, detailsKnown && cab != details.cabinet && cab != lastCabinet, cab > 0);
        if (!cap && lastCapture) strlcpy(received.captureName, details.captureName, sizeof(received.captureName));
        if (!cab && lastCabinet) strlcpy(received.cabinetName, details.cabinetName, sizeof(received.cabinetName));
        if (editPreset == preset && editSlot >= 0) {
            const bool replaced = editSlot == 2 ? received.capture != details.capture || received.bank != details.bank ||
                (received.captureName[0] && strcmp(received.captureName, details.captureName)) :
                editSlot == 3 ? received.cabinet != details.cabinet ||
                (received.cabinetName[0] && strcmp(received.cabinetName, details.cabinetName)) :
                received.models[fxIndex(editSlot)] != details.models[fxIndex(editSlot)];
            if (replaced) {
                abandonEditor();
                page = editorReturn;
            }
        }
        const bool previouslyDirty = details.dirty;
        details = received;
        if (details.capture && details.bank) {
            lastCapture = 5 * (details.bank - 1) + details.capture;
            if (!details.captureName[0]) strlcpy(details.captureName, catalogue.captures[lastCapture - 1], sizeof(details.captureName));
        }
        if (details.cabinet) {
            lastCabinet = details.cabinet;
            if (!details.cabinetName[0]) strlcpy(details.cabinetName, catalogue.cabinets[lastCabinet - 1], sizeof(details.cabinetName));
        }
        detailsKnown = true;
        ++detailsRevision;
        if (!details.dirty && details.bypassKnown && !sliderPending && !parameterToken) {
            baseline = details;
            baselineKnown = onlyReversibleEdits = true;
            localEditsSeen = locallyRestored = false;
            editedParameterSlots = 0;
            if (previouslyDirty) for (auto& parameters : parameterBaselines) parameters.count = 0;
        } else {
            locallyRestored = expected && onlyReversibleEdits && localEditsSeen &&
                              !editedParameterSlots && !sliderPending && !parameterToken && matchesBaseline(details);
        }
        if (presetMutationPending && expected && int32_t(stateAskedAt - sliderAt) >= 0) {
            const bool confirmed = pendingValue < 0
                ? int(slotState(pendingSlot)) == -pendingValue - 1
                : pendingSlot == 2 ? pendingValue == (details.capture ? lastCapture : 0)
                : pendingSlot == 3 ? pendingValue == details.cabinet
                : uint32_t(pendingValue) == details.models[fxIndex(pendingSlot)];
            presetMutationPending = false;
            const int reopen = reopenAfterSelection;
            reopenAfterSelection = -1;
            if (confirmed && reopen >= 0 && activeEpoch == e.presetEpoch) openEditor(reopen);
            if (!confirmed) {
                message = "ALTERACAO NAO CONFIRMADA";
                Serial.println(message);
            }
        }
        if (loadTarget == preset) loadTarget = -1;
        if (editSlot >= 0 && editSlot != 2 && editPreset == preset && !valueCount &&
            slotState(editSlot) == panel::State::On && !selectorChangedAt && !parameterToken)
            readParameters(editSlot, false);
        if (editSlot == 2 && editPreset == preset && !changedParams && !sliderPending && !parameterToken) {
            for (unsigned i = 0; i < 6; ++i) values[i] = originals[i] = details.controls[i] / 255.0f;
        }
    }
    Serial.printf("RX 2 preset=%02u nome=\"%s\" banco=%u capture=%u cab=%u FX=%02x dirty=%u bytes=%u nomes=%u\n",
                  e.presetIndex + 1, e.presetName, e.details.bank, e.details.capture, e.details.cabinet,
                  e.details.enabled, e.details.dirty, unsigned(e.bodyLength), e.hasNames);

    if (operation == Operation::Assign && assignmentPreflight && expected && current) {
        assignmentPreflight = false;
        if (writeAssignment()) {
            phase = Phase::Writing;
            message = "A gravar atribuicao...";
        } else finish(operation, "ATRIBUICAO NAO ENVIADA");
        return;
    }
    if (phase != Phase::Verifying || !expected || !current || detailsRevision == writeAfterRevision ||
        int32_t(stateAskedAt - operationWrittenAt) < 0) return;
    if ((operation == Operation::Save || operation == Operation::Discard) &&
        !e.details.bypassKnown && !e.details.captureName[0] && !e.details.cabinetName[0]) {
        scheduleState(false, 260);
        return;
    }
    if (operation == Operation::Assign) {
        const bool ok = e.presetIndex == source &&
            !memcmp(details.assignments, wantedAssignments, sizeof(wantedAssignments));
        if (!ok && e.presetIndex == source && millis() - operationWrittenAt < 3000) {
            scheduleState(false, 600);
            return;
        }
        finish(operation, ok ? "ATRIBUICAO CONFIRMADA" : "ATRIBUICAO NAO CONFIRMADA", ok);
        return;
    }
    if (operation == Operation::Load && e.presetIndex == target) finish(operation, "PRESET CARREGADO", true);
    if (operation == Operation::Discard && e.presetIndex == source) {
        if (!e.details.dirty) finish(operation, "ALTERACOES DESCARTADAS", true);
        else finish(operation, "RESTAURO NAO CONFIRMADO");
    }
    if (operation == Operation::Save && e.presetIndex == source) {
        finish(operation, e.details.dirty ? "GRAVACAO NAO CONFIRMADA" : "SAVED", !e.details.dirty);
    }
    if ((operation == Operation::Copy || operation == Operation::Rename) && e.hasNames) {
        if (operation == Operation::Rename && !renameAccepted) return;
        const bool ok = namesKnown && !strcmp(names[target], pendingName);
        finish(operation, ok ? (operation == Operation::Copy ? "COPIED" : "RENAMED") : "NOME NAO CONFIRMADO", ok);
    }
}

void event(const nano::Event& e) {
    if (!e.valid) {
        if (e.type == nano::TunerMetering) pitch.valid = false;
        if (e.type == nano::StateResponse) Serial.printf("RX 2 invalido (%u bytes)\n", unsigned(e.bodyLength));
        return;
    }
    switch (e.type) {
        case nano::StateResponse:
            if ((e.hasNames || e.hasSlotNames) && transport::takeCatalogue(catalogue)) namesKnown |= e.hasNames;
            adoptState(e);
            break;
        case nano::PresetChange: {
            const bool fourPresetMode = detailsKnown ? details.fourPresetMode : e.details.fourPresetMode;
            int previousFootswitch = activeFootswitch;
            if (previousFootswitch < 0 && footswitchCache.preset == preset &&
                device::stable(bluetooth.saved.identity) &&
                device::sameStable(footswitchCache.identity, bluetooth.saved.identity))
                previousFootswitch = footswitchCache.slot;
            transport::setUserContext(e.presetEpoch);
            ++count29;
            lastPhysicalPresetAt = e.receivedAt;
            const bool moved = e.presetIndex != preset;
            if (moved && sameInterruptedPreset()) interrupted = {};
            updatePreset(e.presetIndex);
            detailsKnown = false;
            presetMutationPending = false;
            reopenAfterSelection = -1;
            abandonEditor();
            if (page == Page::Selection || page == Page::Parameters) page = Page::Performance;
            activeEpoch = e.presetEpoch;
            activeFootswitch = e.footswitch;
            if (!e.footswitchKnown) {
                int candidate = -1;
                unsigned matches = 0;
                int sameSwitchCandidate = -1;
                unsigned sameSwitchMatches = 0;
                for (int i = 0; i < 4; ++i) {
                    if (!fourPresetMode && i % 2) continue;
                    if (e.details.assignments[i] == e.presetIndex) {
                        candidate = i;
                        ++matches;
                        if (previousFootswitch >= 0 && i / 2 == previousFootswitch / 2) {
                            sameSwitchCandidate = i;
                            ++sameSwitchMatches;
                        }
                    }
                }
                if (matches == 1) activeFootswitch = candidate;
                else if (sameSwitchMatches == 1) activeFootswitch = sameSwitchCandidate;
                else if (e.details.assignments[0] == e.presetIndex) activeFootswitch = 0;
            }
            if (prefsReady && activeFootswitch >= 0 && activeFootswitch < 4 &&
                device::stable(bluetooth.saved.identity)) {
                footswitchCache.version = 1;
                footswitchCache.slot = activeFootswitch;
                footswitchCache.preset = e.presetIndex;
                footswitchCache.identity = bluetooth.saved.identity;
                prefs.putBytes("fs-cache", &footswitchCache, sizeof(footswitchCache));
            }
            modeKnown = true;
            tunerMode = false;
            pitch.valid = false;
            loadTarget = -1;
            const uint8_t ack[] = {0x20, 1};
            transport::send(nano::PresetAck, ack, sizeof(ack), Access::Protocol);
            scheduleState(false, 280);
            if ((phase == Phase::Confirm && !(operation == Operation::Assign && !moved && assignmentPreflight)) ||
                (phase != Phase::Idle && operation != Operation::Load &&
                (source != preset && !(operation == Operation::Copy && preset == target)))) {
                finish(operation, "PRESET MUDOU - CONFIRMACAO CANCELADA");
                page = Page::Performance;
            }

            Serial.printf("RX 29 preset=%02d active=%d raw=%d assignments=%d,%d,%d,%d\n",
                          preset + 1, activeFootswitch, e.footswitch, e.details.assignments[0]+1, e.details.assignments[1]+1,
                          e.details.assignments[2]+1, e.details.assignments[3]+1);
            break;
        }
        case nano::PresetAck:
            if ((operation == Operation::Load || operation == Operation::Discard || operation == Operation::Assign) && phase != Phase::Idle && !e.ok) {
                loadTarget = -1;
                finish(operation, "PRESET RECUSADO");
            }
            break;
        case nano::TunerMode: {
            ++count127;
            modeKnown = true;
            lastTunerModeAt = e.receivedAt;
            tunerMode = e.mode == 1;
            pitch.valid = false;
            if (e.hz >= 400 && e.hz <= 480) referenceHz = e.hz;
            muted = e.muted >= 0 ? e.muted : tunerMode ? 0 : muted;
            Serial.printf("RX 127 modo=%d mute=%d ref=%.1f\n", e.mode, muted, referenceHz);
            break;
        }
        case nano::TunerMetering:
            ++count128;
            if (pitch.receivedAt && e.receivedAt != pitch.receivedAt)
                tunerPeriod = e.receivedAt - pitch.receivedAt;
            pitch = e;
            // NanOS can omit exactly zero and its validity flag is inconsistent.
            pitch.valid = tuner::usable(e.note, e.cents);
            if (!modeKnown && pitch.valid) tunerMode = true;
            if (trace || count128 <= 4 || count128 % 50 == 0) {
                Serial.printf("RX 128 #%u nota=%s cents=%+.2f centrado=%u\n",
                              count128, e.note, e.cents, e.centered);
            }
            break;
        case nano::DirtyChanged:
            if (detailsKnown && e.presetEpoch == activeEpoch) {
                details.dirty = e.details.dirty;
                if (e.details.dirty && !presetMutationPending && !sliderPending && !parameterToken &&
                    (!localEditsSeen || e.receivedAt - localEditAt > 1500)) {
                    onlyReversibleEdits = locallyRestored = false;
                }
                if (!details.dirty) scheduleState(false, 220);
            }
            break;
        case nano::FxResponse:
        case nano::CabResponse:
            if (parameterRequestSlot < 0 ||
                e.presetEpoch != activeEpoch || (e.type == nano::CabResponse) != (parameterRequestSlot == 3) ||
                (e.slot >= 0 && e.type == nano::FxResponse && e.slot != fxIndex(parameterRequestSlot))) break;
            if (parameterVerification) {
                const auto& original = parameterBaselines[parameterRequestSlot];
                if (!sliderPending && !parameterToken && int32_t(parameterReadAt - sliderAt) >= 0 &&
                    original.count && original.count == e.count) {
                    bool unchanged = true;
                    for (unsigned i = 0; i < e.count; ++i)
                        unchanged &= fabsf(original.values[i] - e.parameters[i]) <= 0.001f;
                    if (unchanged) {
                        editedParameterSlots &= ~(1u << parameterRequestSlot);
                        scheduleState(false, 1);
                    }
                }
            } else if (editSlot == parameterRequestSlot && editPreset == preset && e.count) {
                valueCount = e.count;
                memcpy(values, e.parameters, sizeof(values));
                memcpy(originals, e.parameters, sizeof(originals));
                auto& original = parameterBaselines[editSlot];
                if (baselineKnown && !details.dirty && !original.count) {
                    original.count = e.count;
                    memcpy(original.values, e.parameters, sizeof(original.values));
                }
                Serial.printf("RX %lu slot=%d parametros=%u\n", static_cast<unsigned long>(e.type), editSlot, valueCount);
            }
            parameterRequestSlot = -1;
            break;
        case nano::RenameResponse:
            if (operation == Operation::Rename && phase != Phase::Idle) {
                renameAccepted = e.ok;
                if (!e.ok) finish(operation, "RENAME RECUSADO");
                else if (phase == Phase::Verifying) scheduleState(true, 400);
            }
            break;
        case nano::Selector:
            if (detailsKnown && e.presetEpoch == activeEpoch) {
                if (!selectorAwaiting[0]) { selectorBank = details.bank; selectorCapture = details.capture; }
                if (!selectorAwaiting[1]) selectorCabinet = details.cabinet;
                const int v = e.selectorValue;
                if (e.selector == 0 && v >= 1 && v <= 5) { selectorBank = v; selectorAwaiting[0] = true; }
                if (e.selector == 1 && v <= 5) { selectorCapture = v; selectorAwaiting[0] = true; }
                if (e.selector == 3 && v <= 5) { selectorCabinet = v; selectorAwaiting[1] = true; }
                if (e.selector == 4 && v < 25) { selectorBank = v / 5 + 1; selectorCapture = v % 5 + 1; selectorAwaiting[0] = true; }
                if (selectorAwaiting[0] || selectorAwaiting[1]) selectorChangedAt = e.receivedAt;
                if (editSlot == 2 || editSlot == 3) sliderPending = 0;
                scheduleState(false, 230);
            }
            break;
        case nano::Value: case nano::Bypass: case nano::FxType:
        case nano::FxValue: case nano::CabSetting:
            if (!presetMutationPending && !parameterToken && !sliderPending &&
                (!localEditsSeen || e.receivedAt - localEditAt > 1500)) {
                onlyReversibleEdits = locallyRestored = false;
            }
            if (!parameterToken && !sliderPending && !stateDue) scheduleState(false, 250);
            break;
        default: break;
    }
}

void updateLink() {
    const bool now = transport::connected();
    const unsigned generation = transport::generation();
    if (connected == now && generation == linkGeneration) return;
    if (connected && (modified() || phase == Phase::Writing || phase == Phase::Verifying))
        retainChanges(operation == Operation::Save || operation == Operation::Copy || operation == Operation::Discard);
    connected = now;
    transport::setUserContext(0);
    activeEpoch = 0;
    activeFootswitch = -1;
    baselineKnown = presetMutationPending = recentlySaved = false;
    reopenAfterSelection = -1;
    onlyReversibleEdits = localEditsSeen = locallyRestored = false;
    editedParameterSlots = 0;
    for (auto& parameters : parameterBaselines) parameters.count = 0;
    linkGeneration = generation;
    preset = -1;
    namesKnown = detailsKnown = false;
    memset(&catalogue, 0, sizeof(catalogue));
    details = {};
    pitch = {};
    modeKnown = tunerMode = false;
    muted = -1;
    referenceHz = 0;
    lastCapture = lastCabinet = initialRetries = 0;
    selectorChangedAt = 0;
    selectorAwaiting[0] = selectorAwaiting[1] = false;
    count29 = 0;
    stateDue = stateDeadline = stateAskedAt = lastPhysicalPresetAt = 0;
    stateFull = false;
    parameterRequestSlot = -1;
    parameterToken = tunerToken = 0;
    lastTunerModeAt = 0;
    loadTarget = -1;
    abandonEditor();
    if (phase != Phase::Idle) finish(operation, "LIGACAO INTERROMPIDA");
    operation = Operation::None;
    selectionSlot = -1;
    assignmentTarget = -1;
    assignmentPreflight = false;
    if (now) scheduleState(true, 300);
    else if (page != Page::Settings && page != Page::Calibrate &&
             page != Page::Bluetooth && page != Page::Alias) page = Page::Performance;
}

void processResults() {
    transport::Result r;
    while (transport::result(r)) {
        if (tunerToken && r.token == tunerToken) {
            tunerToken = 0;
            if (r.ok) {
                if (!lastTunerModeAt || int32_t(lastTunerModeAt - tunerAskedAt) < 0) {
                    if (tunerMode != requestedTunerMode) pitch.valid = false;
                    tunerMode = requestedTunerMode;
                    modeKnown = !tunerMode;
                    if (!tunerMode) page = Page::Performance;
                }
                scheduleState(false, 500);
            }
        }
        if (parameterToken && r.token == parameterToken) {
            parameterToken = 0;
            if (!r.ok) {
                message = "ESCRITA DE PARAMETRO RECUSADA";
                sliderPending = 0;
                reverting = false;
                Serial.println(message);
            } else if (reverting && !sliderPending) {
                reverting = false;
                changedParams = 0;
                scheduleState(false, 400);
            } else if (!sliderPending) scheduleState(false, 400);
            if (r.ok && !sliderPending && editPreset == preset && editSlot >= 0 && editSlot != 2 &&
                parameterBaselines[editSlot].count) {
                verificationSlot = editSlot;
                parameterVerifyAt = millis() + 320;
            }
        }
        if (phase != Phase::Writing || r.token != activeToken) continue;
        if (!r.ok) {
            loadTarget = -1;
            finish(operation, "ESCRITA BLE RECUSADA");
            continue;
        }
        writeAfterRevision = detailsRevision;
        operationWrittenAt = millis();
        phase = Phase::Verifying;
        if (operation == Operation::Rename && !renameAccepted) continue;
        scheduleState(operation == Operation::Copy || operation == Operation::Rename, 450);
    }
    if (presetMutationPending && int32_t(millis() - mutationDeadline) >= 0) {
        presetMutationPending = false;
        reopenAfterSelection = -1;
        message = "ALTERACAO NAO CONFIRMADA";
    }
    if (parameterRequestSlot >= 0 && int32_t(millis() - parameterDeadline) >= 0) parameterRequestSlot = -1;
    if ((phase == Phase::Writing || phase == Phase::Verifying || assignmentPreflight) && int32_t(millis() - operationDeadline) >= 0) {
        loadTarget = -1;
        finish(operation, "OPERACAO NAO CONFIRMADA");
    }
}

void openBrowser() {
    browserReturn = page;
    firstPreset = constrain(preset - 2, 0, 59);
    page = Page::Browser;
}

void requestLoad(int index, bool confirmed = false, bool discard = false) {
    if (!allowUser() || !detailsKnown || presetMutationPending || sliderPending || parameterToken || index < 0 || index >= 64 ||
        (phase != Phase::Idle && !confirmed) || stateDeadline) return;
    if (index == preset && !discard) {
        page = Page::Performance;
        return;
    }
    if ((modified() || changedParams) && !confirmed) {
        operation = Operation::Load;
        phase = Phase::Confirm;
        target = index;
        source = preset;
        pendingName[0] = 0;
        message = "Descartar as alteracoes do preset atual?";
        page = Page::Confirm;
        return;
    }
    uint8_t payload[50];
    int8_t assignments[4];
    memcpy(assignments, details.assignments, sizeof(assignments));
    const auto slot = discard ? resolvedFootswitch() : -1;
    for (int i = 0; i < 4; ++i)
        if ((slot >= 0 && i != slot) || (i % 2 && !details.fourPresetMode)) assignments[i] = -1;
    const size_t size = command::preset(index, assignments, payload);
    activeToken = nextToken();
    if (!transport::send(nano::PresetChange, payload, size, Access::User, activeToken)) return;
    loadTarget = index;
    target = index;
    source = preset;
    operation = discard ? Operation::Discard : Operation::Load;
    phase = Phase::Writing;
    stateDue = 0;
    stateFull = false;
    operationDeadline = millis() + 9000;
    page = discard ? Page::Confirm : Page::Performance;
}

unsigned choiceCount() {
    if (selectionSlot < 0) return 0;
    if (selectionSlot == 2) return nano::CaptureCount;
    if (selectionSlot == 3) return nano::CabinetCount;
    return NANO_SLOT_MODEL_COUNT[fxIndex(selectionSlot)] + 1;
}

const char* choiceName(unsigned index) {
    if (index >= choiceCount()) return nullptr;
    if (selectionSlot == 2) return catalogue.captures[index][0] ? catalogue.captures[index] : nullptr;
    if (selectionSlot == 3) return catalogue.cabinets[index][0] ? catalogue.cabinets[index] : nullptr;
    if (!index) return "EMPTY";
    const auto* model = modelById(NANO_SLOT_MODELS[fxIndex(selectionSlot)][index - 1]);
    return model ? model->name : nullptr;
}

void openSelection(int slot) {
    if (!allowUser() || !detailsKnown || phase != Phase::Idle || presetMutationPending ||
        sliderPending || parameterToken) return;
    selectionSlot = slot;
    firstChoice = 0;
    message = "";
    if (slot == 2 || slot == 3) scheduleState(true, 1);
    page = Page::Selection;
}

bool changeSlot(int slot, int value, uint32_t command, const uint8_t* payload, size_t size) {
    if (!allowUser() || !detailsKnown || phase != Phase::Idle || presetMutationPending ||
        sliderPending || parameterToken || stateDeadline) return false;
    if (!transport::send(command, payload, size, Access::User)) return false;
    pendingSlot = slot;
    pendingValue = value;
    presetMutationPending = true;
    mutationDeadline = millis() + RequestTimeoutMs + 500;
    sliderAt = localEditAt = millis();
    locallyRestored = false;
    localEditsSeen = true;
    if (command == nano::Selector) {
        if (slot == 2) {
            selectorBank = value ? (value - 1) / 5 + 1 : details.bank;
            selectorCapture = value ? (value - 1) % 5 + 1 : 0;
        } else selectorCabinet = value;
        selectorAwaiting[slot - 2] = true;
        selectorChangedAt = sliderAt;
    }
    if (command == nano::FxType || (command == nano::Selector && value &&
        value != (slot == 2 ? lastCapture : lastCabinet))) onlyReversibleEdits = false;
    scheduleState(false, 420);
    return true;
}

void chooseModel(unsigned row) {
    const unsigned i = firstChoice + row;
    if (!choiceName(i)) return;
    uint8_t payload[9];
    const int slot = selectionSlot;
    if (slot == 2 || slot == 3) {
        const uint8_t selector[] = {0x18, uint8_t(slot == 2 ? 4 : 3), 0x20, uint8_t(slot == 2 ? i : i + 1)};
        if (!changeSlot(slot, i + 1, nano::Selector, selector, sizeof(selector))) return;
    } else {
        const int fx = fxIndex(slot);
        const uint32_t model = i ? NANO_SLOT_MODELS[fx][i - 1] : 0;
        const auto size = command::effect(fx, model, payload);
        if (!changeSlot(slot, model, nano::FxType, payload, size)) return;
    }
    reopenAfterSelection = editSlot == slot || slot == 2 || slot == 3 ? slot : -1;
    abandonEditor();
    page = editorReturn;
}

void toggleSlot(int slot) {
    if (!allowUser() || !detailsKnown || phase != Phase::Idle) return;
    const auto state = slotState(slot);
    if (state == panel::State::Empty) {
        editorReturn = page;
        return openSelection(slot);
    }
    if (state != panel::State::On && state != panel::State::Off) return;
    const bool on = state == panel::State::On;
    if (slot == 2 || slot == 3) {
        const auto index = slot == 2 ? lastCapture : lastCabinet;
        if (!index) return;
        const char* selected = slot == 2 ? details.captureName : details.cabinetName;
        const char* available = slot == 2 ? catalogue.captures[index - 1] : catalogue.cabinets[index - 1];
        if (!*available || strcmp(selected, available)) return;
        const uint8_t selector = slot == 3 ? 3 : on ? 1 : 4;
        const uint8_t value = on ? 0 : slot == 3 ? lastCabinet : lastCapture - 1;
        const uint8_t payload[] = {0x18, selector, 0x20, value};
        changeSlot(slot, on ? 0 : index, nano::Selector, payload, sizeof(payload));
    } else {
        const uint8_t payload[] = {8, 1, 0x18, uint8_t(4 + fxIndex(slot)), 0x20, uint8_t(on)};
        changeSlot(slot, -1 - int(on ? panel::State::Off : panel::State::On), nano::Bypass, payload, sizeof(payload));
    }
}

bool readParameters(int slot, bool verification) {
    if (parameterRequestSlot >= 0 || !detailsKnown || (slot == 3 && !details.cabinet)) return false;
    const uint8_t fx[] = {8, 3, 0x18, uint8_t(fxIndex(slot))};
    const uint8_t cab[] = {0x18, 0, 0x20, uint8_t(details.cabinet - 1)};
    if (!transport::send(slot == 3 ? nano::CabRead : nano::FxRead, slot == 3 ? cab : fx, 4, Access::Read)) return false;
    parameterRequestSlot = slot;
    parameterReadAt = millis();
    parameterDeadline = parameterReadAt + 3500;
    parameterVerification = verification;
    return true;
}

void pollParameterVerification() {
    if (verificationSlot < 0 || parameterToken || sliderPending || phase != Phase::Idle ||
        int32_t(millis() - parameterVerifyAt) < 0) return;
    if (readParameters(verificationSlot, true)) verificationSlot = -1;
}

void openEditor(int slot) {
    if (!allowUser() || !detailsKnown || phase != Phase::Idle || parameterRequestSlot >= 0 || parameterToken ||
        sliderPending || presetMutationPending) return;
    editorReturn = page;
    const auto state = slotState(slot);
    if (state == panel::State::Empty || (state == panel::State::Off && slot == 3)) return openSelection(slot);
    if (state != panel::State::On && state != panel::State::Off) return;
    if (slot != 2 && slot != 3 && !modelFor(slot)) return openSelection(slot);
    editSlot = slot;
    editPreset = preset;
    firstParam = valueCount = 0;
    changedParams = 0;
    message = "";
    page = Page::Parameters;
    if (slot == 2) {
        for (unsigned i = 0; i < 6; ++i) values[i] = originals[i] = details.controls[i] / 255.0f;
        valueCount = 6;
        return;
    }
    if (state == panel::State::On) readParameters(slot, false);
    else message = "Ativa o efeito para editar parametros";
}

unsigned editorCount() {
    const auto* model = modelFor(editSlot);
    return model ? min(unsigned(model->param_count), unsigned(valueCount)) : valueCount;
}

void setParameter(unsigned row, float position) {
    if (!allowUser() || reverting || editPreset != preset || row >= 6 || phase != Phase::Idle ||
        presetMutationPending || (editSlot == 2 && selectorAwaiting[0]) || (editSlot == 3 && selectorAwaiting[1])) return;
    const unsigned i = firstParam + row;
    if (i >= editorCount()) return;
    float value = constrain(position, 0.0f, 1.0f);
    const auto* model = modelFor(editSlot);
    if (model) {
        const auto& spec = model->params[i];
        if (spec.kind == NANO_PARAM_ENUM && spec.option_count > 1) {
            const auto steps = spec.option_count - 1;
            value = roundf(value * steps) / steps;
        } else if (spec.step > 0 && spec.max > spec.min) {
            const float skew = spec.skew > 0 ? spec.skew : 1;
            const float range = spec.max - spec.min;
            const float physical = powf(value, 1.0f/skew) * range;
            value = powf(constrain(roundf(physical/spec.step)*spec.step/range,0.0f,1.0f),skew);
        }
    } else if (editSlot == 2) value = roundf(value * 255) / 255;
    if (fabsf(value - values[i]) < 0.00005f) return;
    values[i] = value;
    sliderPending |= 1u << i;
    if (fabsf(values[i] - originals[i]) < 0.003f) changedParams &= ~(1u << i);
    else changedParams |= 1u << i;
}

void pollSliders() {
    if (!sliderPending || parameterToken || !allowUser() || editPreset != preset ||
        millis() - sliderAt < SliderIntervalMs) return;
    const unsigned i = __builtin_ctz(sliderPending);
    uint8_t payload[11];
    const size_t n = command::parameter(editSlot, i, values[i], payload);
    const uint32_t type = editSlot == 2 ? nano::Value : editSlot == 3 ? nano::CabSetting : nano::FxValue;
    const uint16_t token = nextToken();
    if (!transport::send(type, payload, n, Access::User, token)) return;
    parameterToken = token;
    sliderPending &= ~(1u << i);
    sliderAt = localEditAt = millis();
    localEditsSeen = true;
    locallyRestored = false;
    if (editSlot != 2) editedParameterSlots |= 1u << editSlot;
}

void confirmSave(Operation op, int index) {
    if (index < 0 || !allowUser()) return;
    source = preset;
    target = index;
    operation = op;
    phase = Phase::Confirm;
    message = op == Operation::Assign ? "Gravar apenas a atribuicao no Nano?" :
              op == Operation::Discard ? "Restaurar a versao gravada?" :
              op == Operation::Rename ? "Confirmar mudanca de nome?" : "Confirmar gravacao deste preset?";
    page = Page::Confirm;
}

bool validName(int index) {
    const size_t length = strlen(pendingName);
    if (length < 4 || pendingName[0] == ' ' || pendingName[length - 1] == ' ') return false;
    for (int i = 0; i < 64; ++i) {
        if (i != index && !strcasecmp(pendingName, names[i])) return false;
    }
    return true;
}

void commit() {
    if (!allowUser() || source != preset || phase != Phase::Confirm || stateDeadline ||
        sliderPending || parameterToken || presetMutationPending) return;
    if (operation == Operation::Assign) {
        if (assignmentPreflight) return;
        if (modified()) return finish(operation, "GRAVA OU DESCARTA AS ALTERACOES PRIMEIRO");
        assignmentPreflight = true;
        operationDeadline = millis() + 16000;
        message = "A verificar estado e atribuicoes...";
        return scheduleState(false, 1);
    }
    if (operation == Operation::Discard) return requestLoad(source, true, true);
    if (operation == Operation::Load) return requestLoad(target, true);
    if (!namesKnown || !validName(target) || !detailsKnown) return;
    if ((operation == Operation::Copy || operation == Operation::Rename) && !strcmp(names[target], pendingName)) {
        message = "Escolhe um nome diferente para confirmar.";
        return;
    }
    // A normal save is verifiable when the Nano reports a dirty preset before the write.
    if (operation == Operation::Save && !details.dirty) {
        if (modified()) finish(operation, "ESTADO DA GRAVACAO INCERTO");
        else finish(Operation::None, "SEM ALTERACOES POR GRAVAR");
        return;
    }
    const bool rename = operation == Operation::Rename;
    uint8_t payload[nano::MaxCommand];
    const size_t n = command::name(target, pendingName, rename, payload);
    activeToken = nextToken();
    if (!n || !transport::send(rename ? nano::Rename : nano::SavePreset, payload, n, Access::User, activeToken)) return;
    saveWasModified = modified();
    renameAccepted = false;
    phase = Phase::Writing;
    stateDue = 0;
    stateFull = false;
    operationDeadline = millis() + 12500;
    message = "A AGUARDAR O NANO";
}

void tunerCommand(bool on, float hz, bool mute) {
    if (!allowUser() || phase != Phase::Idle || tunerToken || (on && (hz < 400 || hz > 480))) return;
    uint8_t payload[11];
    const size_t size = command::tuner(on, hz, mute, payload);
    const uint16_t token = nextToken();
    if (!transport::send(nano::TunerMode, payload, size, Access::User, token)) return;
    tunerToken = token;
    tunerAskedAt = millis();
    requestedTunerMode = on;
}

void setBrightness(int x) {
    brightness = constrain((x - 72) * 100 / 231, 10, 100);
    panel::brightness(brightness);
}

void saveBrightness() {
    if (prefsReady) prefs.putUChar("bright", brightness);
}

void beginCalibration() {
    calibrationStep = 0;
    page = Page::Calibrate;
}

void calibrationTap(Point p) {
    calibrationPoints[calibrationStep++] = p;
    if (calibrationStep < 4) return;
    if (touch::calibrate(calibrationPoints, calibration)) {
        calibrated = true;
        if (prefsReady) prefs.putBytes("touch", &calibration, sizeof(calibration));
        page = Page::Settings;
        message = "Touch calibrado";
        Serial.println(message);
    } else {
        Serial.println("Calibracao invalida - repetir as quatro cruzes");
        calibrationStep = 0;
    }
}

bool isTunerPage(Page candidate) {
    return candidate == Page::Tuner || candidate == Page::TunerStrobe || candidate == Page::TunerDigital;
}

Page activePage() {
    if (tunerMode && page != Page::Calibrate && page != Page::Settings && page != Page::TunerSettings &&
        page != Page::DisplaySettings && page != Page::SystemSettings && page != Page::PowerSettings && page != Page::PerformanceSettings && page != Page::Bluetooth && page != Page::Alias)
        return tunerPrefs.mode == 1 ? Page::TunerStrobe : tunerPrefs.mode == 2 ? Page::TunerDigital : Page::Tuner;
    return page;
}

void tunerOption(unsigned arg, uint32_t held) {
    if (arg < 3) tunerPrefs.mode = arg;
    else if (arg < 7) tunerPrefs.flags ^= 1u << (arg - 3);
    else if (arg == 7) tunerPrefs.smoothing = (tunerPrefs.smoothing + 1) % 6;
    else if (arg == 8) tunerPrefs.speed = tunerPrefs.speed % 10 + 1;
    else if (arg == 9) tunerPrefs.tolerance = tunerPrefs.tolerance >= 50 ? 5 : tunerPrefs.tolerance + 5;
    else if (arg == 10) tunerPrefs.timeout = tunerPrefs.timeout >= 1500 ? 250 : tunerPrefs.timeout + 250;
    else if (arg <= 13) tunerPrefs.colors[arg - 11] = (tunerPrefs.colors[arg - 11] + 1) % 4;
    else if (arg == 14 && tunerMode && muted >= 0) return tunerCommand(true, referenceHz, muted == 0);
    else if (arg == 15 && tunerMode && muted >= 0)
        return tunerCommand(true, constrain(int(lroundf(referenceHz)) + (held >= 500 ? -1 : 1), 400, 480), muted != 0);
    else if (arg > 13) return;
    if (prefsReady) prefs.putBytes("tuner-ui", &tunerPrefs, sizeof(tunerPrefs));
}

int footerHit(Point p) {
    for (int i = 0; i < 4; ++i) {
        if (panel::footer(i).contains(p)) return i;
    }
    return -1;
}

void bluetoothClick(Point p, int key, uint32_t held) {
    if (key == 0) { page = Page::Settings; message = ""; return; }
    if (key == 1) firstDevice = max(0, firstDevice - 3);
    if (key == 2) firstDevice = min(max(0, int(bluetooth.count) - 3), firstDevice + 3);
    if (key == 3 && device::stable(bluetooth.saved.identity)) {
        strlcpy(aliasDraft, bluetooth.saved.alias, sizeof(aliasDraft));
        message = "";
        page = Page::Alias;
        return;
    }
    for (unsigned row = 0; row < 3; ++row) {
        if (firstDevice + row < bluetooth.count && panel::deviceRow(row).contains(p)) {
            selectedDevice = bluetooth.found[firstDevice + row].address;
            return;
        }
    }
    if (panel::bluetoothAction(0, 0).contains(p)) {
        firstDevice = 0;
        selectedDevice = {};
        transport::manage(DeviceAction::Scan);
    }
    if (panel::bluetoothAction(0, 1).contains(p)) {
        transport::manage(DeviceAction::Connect, selectedDevice, nullptr,
                          device::kind(selectedDevice) == device::AddressKind::Invalid);
    }
    if (panel::bluetoothAction(0, 2).contains(p)) transport::manage(DeviceAction::Disconnect);
    if (panel::bluetoothAction(1, 0).contains(p)) transport::manage(DeviceAction::AutoReconnect);
    if (panel::bluetoothAction(1, 1).contains(p)) transport::manage(DeviceAction::Release);
    if (panel::bluetoothAction(1, 2).contains(p)) {
        if (held >= 800) {
            selectedDevice = {};
            transport::manage(DeviceAction::Forget);
            message = "";
        } else message = "Manter premido para esquecer";
    } else message = "";
}

void aliasClick(Point p, int key) {
    size_t length = strlen(aliasDraft);
    if (key == 0) { page = Page::Bluetooth; message = ""; return; }
    if (key == 1 && length) aliasDraft[--length] = 0;
    if (key == 3 && transport::manage(DeviceAction::Alias, {}, aliasDraft)) {
        page = Page::Bluetooth;
        message = "";
        return;
    }
    for (unsigned i = 0; panel::Keys[i] && length + 1 < sizeof(aliasDraft); ++i) {
        if (!panel::key(i).contains(p)) continue;
        aliasDraft[length] = panel::Keys[i];
        aliasDraft[length + 1] = 0;
        return;
    }
}

void navigate(unsigned destination) {
    if (phase != Phase::Idle) return;
    message = "";
    switch (destination) {
        case 0: openBrowser(); break;
        case 1: page = Page::Signal; break;
        case 2: page = Page::Settings; break;
        case 3: selectedDevice = {}; firstDevice = 0; page = Page::Bluetooth; break;
        case 4: page = Page::Performance; break;
        case 5: case 7:
            if (destination == 5 && !modified() && !(sameInterruptedPreset() && interrupted.error)) return;
            renameOptions = destination == 7;
            saveReturn = page;
            page = Page::Save;
            break;
        case 6: page = Page::Menu; break;
        case 8: page = Page::Footswitches; break;
        case 9: page = Page::TunerSettings; break;
        case 10: page = Page::DisplaySettings; break;
        case 11: page = Page::SystemSettings; break;
        case 13: page = Page::PerformanceSettings; break;
        case 14: page = Page::PowerSettings; break;
        case 12: beginCalibration(); break;
    }
}

void saveAction(panel::ui::Action action) {
    using panel::ui::Action;
    if (phase != Phase::Idle) return;
    if (action == Action::PresetCancel) {
        operation = Operation::None;
        page = saveReturn;
        return;
    }
    if (!allowUser() || !detailsKnown || presetMutationPending) return;
    if (action == Action::PresetDiscard && modified()) return confirmSave(Operation::Discard, preset);
    if (!namesKnown || preset < 0) return;
    if (action == Action::PresetSave && names[preset][0]) {
        strlcpy(pendingName, names[preset], sizeof(pendingName));
        confirmSave(Operation::Save, preset);
    } else if (action == Action::PresetCopy) {
        operation = Operation::Copy;
        source = preset;
        openBrowser();
    } else if (action == Action::PresetRename) {
        operation = Operation::Rename;
        source = target = preset;
        pendingName[0] = 0;
        page = Page::Name;
    }
}

void click(Point p, uint32_t held, bool prolonged = false) {
    const Page current = activePage();
    const auto hit = prolonged ? panel::ui::longHit(current, p) : panel::ui::hit(current, p);
    using panel::ui::Action;
    if ((current == Page::PowerSettings || current == Page::SystemSettings) && hit.action == Action::SettingsPower) {
        displaySleeping = true;
        panel::brightness(0);
        return;
    }
    if ((current == Page::Performance || current == Page::PerformanceSettings || current == Page::SystemSettings) &&
        hit.action == Action::SettingsLock) {
        // Unlocking is deliberately a hold action. The layout now dispatches
        // it at the shared hold threshold, while old layouts retain 800 ms.
        if (!stageLock || prolonged || held >= 800) {
            stageLock = !stageLock;
            transport::setStageLock(stageLock);
            if (stageLock) sliderPending = 0;
        }
        return;
    }
    if (current == Page::Parameters) {
        if (hit.action == Action::EffectEditorToggle && editSlot >= 0) return toggleSlot(editSlot);
        if (hit.action == Action::ParameterStep) {
            const auto* model = modelFor(editSlot);
            const unsigned i = firstParam + hit.arg;
            if (!model || i >= editorCount()) return;
            const unsigned count = model->params[i].option_count;
            if (count < 2) return;
            const int step = lroundf(values[i] * (count - 1));
            const int direction = p.x < hit.rect.x + hit.rect.w / 2 ? -1 : 1;
            const int chosen = count == 2 ? 1 - step : (step + direction + count) % count;
            return setParameter(hit.arg, float(chosen)/(count - 1));
        }
    }
    if (hit.action == Action::TunerOption && current == Page::TunerSettings) return tunerOption(hit.arg, held);
    if (isTunerPage(current)) {
        if (hit.action == Action::ScreenNavigate) return navigate(hit.arg);
        if (hit.action == Action::TunerClose) return tunerCommand(false, 0, false);
        if (hit.action == Action::TunerMute) return tunerOption(14, held);
        if (hit.action == Action::TunerReference) return tunerOption(15, held);
        return;
    }
    if (hit.action == Action::FootswitchChoose && current == Page::Footswitches) {
        if (!allowUser() || !detailsKnown || !namesKnown || phase != Phase::Idle || (!details.fourPresetMode && hit.arg % 2)) return;
        assignmentTarget = hit.arg;
        openBrowser();
        firstPreset = constrain(int(details.assignments[hit.arg]) - 2, 0, 59);
        return;
    }
    if (hit.action == Action::ScreenNavigate && (current == Page::Footswitches || current == Page::Settings ||
        current == Page::DisplaySettings || current == Page::SystemSettings || current == Page::TunerSettings ||
        current == Page::PowerSettings || current == Page::PerformanceSettings)) {
        navigate(hit.arg);
        return;
    }
    if (current == Page::Performance || current == Page::Menu) {
        switch (hit.action) {
            case Action::ScreenNavigate: navigate(hit.arg); break;
            case Action::EffectToggle: toggleSlot(hit.arg); break;
            case Action::EffectEdit: openEditor(hit.arg); break;
            case Action::PresetPrevious: if (preset >= 0) requestLoad((preset + 63) % 64); break;
            case Action::PresetNext: if (preset >= 0) requestLoad((preset + 1) % 64); break;
            default: break;
        }
        return;
    }
    if (current == Page::Save && hit.action != Action::ScreenNavigate) return saveAction(hit.action);
    if (current == Page::Selection) {
        if (hit.action == Action::SelectionChoose) chooseModel(hit.arg);
        if (hit.action == Action::SelectionScroll)
            firstChoice = constrain(int(firstChoice) + (hit.arg ? 5 : -5), 0, max(0, int(choiceCount()) - 1));
        if (hit.action == Action::SelectionBack || hit.action == Action::ScreenNavigate)
            page = editSlot >= 0 ? Page::Parameters : editorReturn;
        return;
    }
    if (current == Page::Parameters && hit.action == Action::EffectSelect && editSlot >= 0)
        return openSelection(editSlot);
    p = panel::ui::target(current, hit);
    if (p.x < 0) return;
    const int key = footerHit(p);
    if (p.y < 36 && current != Page::Calibrate && phase == Phase::Idle) {
        message = "";
        page = Page::Settings;
        return;
    }
    switch (current) {
        case Page::Performance: case Page::Menu: case Page::Selection: case Page::Save:
        case Page::TunerStrobe: case Page::TunerDigital: case Page::Footswitches:
        case Page::TunerSettings:
            break;
        case Page::Tuner:
            if (key == 0) tunerCommand(false, 0, false);
            if (key == 1 && muted >= 0) {
                const int hz = lroundf(referenceHz) + (held >= 500 ? -1 : 1);
                tunerCommand(true, constrain(hz, 400, 480), muted != 0);
            }
            if (key == 2 && muted >= 0) tunerCommand(true, referenceHz, muted == 0);
            break;
        case Page::Browser:
            if (key == 0) { page = browserReturn; assignmentTarget = -1; }
            if (key == 1) firstPreset = max(0, firstPreset - 5);
            if (key == 2) firstPreset = min(59, firstPreset + 5);
            for (int row = 0; row < 5; ++row) {
                if (!panel::listRow(row).contains(p)) continue;
                const int index = firstPreset + row;
                if (assignmentTarget >= 0 && browserReturn == Page::Footswitches) {
                    if (names[index][0] && index != details.assignments[assignmentTarget])
                        confirmSave(Operation::Assign, index);
                } else if (operation == Operation::Copy && browserReturn == Page::Save) {
                    if (index != preset && allowUser()) {
                        target = index;
                        pendingName[0] = 0;
                        page = Page::Name;
                    }
                } else {
                    requestLoad(index);
                }
            }
            if (key == 0 && operation == Operation::Copy) operation = Operation::None;
            break;
        case Page::Signal:
            if (key == 0) page = Page::Performance;
            if (key == 3 && allowUser()) navigate(7);
            for (int slot = 0; slot < 7; ++slot) {
                if (!panel::chainRow(slot).contains(p)) continue;
                if (held >= 500) openEditor(slot);
                else toggleSlot(slot);
            }
            break;
        case Page::Parameters:
            if (key == 0 && !sliderPending && !parameterToken) {
                const int toVerify = verificationSlot;
                abandonEditor();
                verificationSlot = toVerify;
                page = editorReturn;
            }
            if (key == 1 && allowUser() && changedParams) {
                memcpy(values, originals, sizeof(values));
                sliderPending = changedParams;
                reverting = true;
            }
            if (key == 2 && editorCount() > 6) firstParam = firstParam + 6 < editorCount() ? firstParam + 6 : 0;
            if (key == 3 && allowUser() && !sliderPending && !parameterToken) {
                const int toVerify = verificationSlot;
                abandonEditor();
                verificationSlot = toVerify;
                page = editorReturn;
                navigate(7);
            }
            break;
        case Page::Name: {
            size_t length = strlen(pendingName);
            for (unsigned i = 0; panel::Keys[i] && length < sizeof(pendingName) - 1; ++i) {
                if (!panel::key(i).contains(p)) continue;
                pendingName[length++] = panel::Keys[i];
                pendingName[length] = 0;
                break;
            }
            if (key == 0) { operation = Operation::None; page = Page::Save; }
            if (key == 1 && length) pendingName[length - 1] = 0;
            if (key == 3) {
                if (validName(target) && strcmp(pendingName, names[target])) confirmSave(operation, target);
                else message = "Nome diferente e unico, com 4+ carateres";
            }
            break;
        }
        case Page::Confirm:
            if (key == 0 && phase == Phase::Confirm) {
                page = operation == Operation::Assign ? Page::Browser :
                       operation == Operation::Load ? Page::Performance : Page::Save;
                assignmentPreflight = false;
                operation = Operation::None;
                phase = Phase::Idle;
                message = "";
            }
            if (key == 3) commit();
            break;
        case Page::Settings: case Page::DisplaySettings: case Page::SystemSettings:
        case Page::PowerSettings: case Page::PerformanceSettings:
            if (key == 0) { page = Page::Performance; message = ""; }
            if (Rect{10, 67, 146, 34}.contains(p)) {
                selectedDevice = {};
                firstDevice = 0;
                message = "";
                page = Page::Bluetooth;
            }
            if (Rect{164, 67, 146, 34}.contains(p)) {
                if (!stageLock || held >= 800) {
                    stageLock = !stageLock;
                    transport::setStageLock(stageLock);
                    if (stageLock) sliderPending = 0;
                    message = stageLock ? "Stage Lock ativo" : "Controlos desbloqueados";
                } else message = "Manter premido para desbloquear";
            }
            if (Rect{10, 108, 146, 34}.contains(p)) beginCalibration();
            if (Rect{164, 108, 146, 34}.contains(p)) {
                static char diag[49];
                snprintf(diag, sizeof(diag), "BLE RX %u   HEAP %u KB", transport::received(), ESP.getFreeHeap() / 1024);
                message = diag;
            }
            break;
        case Page::Calibrate:
            break;
        case Page::Bluetooth:
            bluetoothClick(p, key, held);
            break;
        case Page::Alias:
            aliasClick(p, key);
            break;
    }
}

// Keep the controller's existing range and quantization when a slider moves.
int sliderX(Point point, Rect track, int base, int range) {
    return base + constrain(int(point.x) - track.x, 0, track.w - 1) * range / max(1, int(track.w) - 1);
}

void pollTouch() {
    using panel::ui::Action;
    Point raw;
    const uint32_t now = millis();
    if (touch::sample(raw)) {
        rawLast = raw;
        lastContact = now;
        const Point p = calibrated ? touch::toScreen(raw, calibration) : Point{};
        touchLast = p;
        if (!touchDown) {
            touchDown = true;
            touchStart = p;
            touchPage = activePage();
            touchPreset = preset;
            touchEpoch = activeEpoch;
            downAt = now;
            touchDragged = touchConsumed = false;
            knobLastY = p.y;
            const auto control = panel::ui::hit(touchPage, p);
            knobTravel = control.action == Action::ParameterAdjust && firstParam + control.arg < editorCount()
                ? values[firstParam + control.arg] : 0;
            if (displaySleeping) {
                displaySleeping = false;
                panel::brightness(brightness);
                touchConsumed = true;
            }
        }
        if (abs(touchStart.y - p.y) >= 14 || abs(touchStart.x - p.x) >= 14) touchDragged = true;
        if (!calibrated || touchConsumed || now - downAt < 30 ||
            touchPage != activePage() || touchPreset != preset || touchEpoch != activeEpoch) return;
        const auto hit = panel::ui::hit(touchPage, touchStart);
        if (hit.action == Action::ParameterAdjust) {
            const int movement = knobLastY - p.y;
            if (abs(movement) >= 2) {
                const float speed = abs(p.x - touchStart.x) > 18 ? 0.0015f : 0.008f;
                knobTravel = constrain(knobTravel + movement * speed, 0.0f, 1.0f);
                knobLastY = p.y;
                setParameter(hit.arg, knobTravel);
            }
            return;
        }
        if (hit.action == Action::SettingsBrightness) return setBrightness(sliderX(p, hit.rect, 72, 231));
        if (!touchDragged && now - downAt >= panel::ui::HoldMs &&
            panel::ui::longHit(touchPage, touchStart).action != Action::None) {
            touchConsumed = true;
            click(touchStart, now - downAt, true);
        }
        return;
    }
    if (!touchDown || now - lastContact < 35) return;
    touchDown = false;
    const auto held = lastContact - downAt;
    if (held < 30 || touchConsumed || touchPage != activePage() || touchPreset != preset || touchEpoch != activeEpoch) return;
    if (touchPage == Page::Calibrate) return calibrationTap(rawLast);
    if (!calibrated) {
        if (held >= 1000) beginCalibration();
        return;
    }
    const int dx = touchLast.x - touchStart.x, dy = touchLast.y - touchStart.y;
    if (panel::ui::hit(touchPage, touchStart, Action::PresetHeaderSwipe).action == Action::PresetHeaderSwipe &&
        abs(dx) >= 30 && abs(dx) > 2 * abs(dy) && preset >= 0) {
        return requestLoad((preset + (dx > 0 ? 63 : 1)) % 64);
    }
    if (panel::ui::hit(touchPage, touchStart, Action::PresetSwipe).action == Action::PresetSwipe && abs(dy) >= 18) {
        const int delta = dy / 20 ? dy / 20 : dy > 0 ? 1 : -1;
        firstPreset = constrain(firstPreset - delta, 0, 59);
        return;
    }
    const auto hit = panel::ui::hit(touchPage, touchStart);
    if (hit.action == Action::SettingsBrightness) return saveBrightness();
    if (!touchDragged && hit.action != Action::ParameterAdjust) {
        if (held >= panel::ui::HoldMs && panel::ui::longHit(touchPage, touchStart).action != Action::None)
            click(touchStart, held, true);
        else click(touchStart, held);
    }
}

void parameterLabel(unsigned i, char (&number)[28]) {
    const auto* model = modelFor(editSlot);
    const float position = values[i];
    if (model) {
        const auto& p = model->params[i];
        if (p.kind == NANO_PARAM_ENUM && p.options && p.option_count) {
            int option = lroundf(position * (p.option_count - 1));
            const char* label = p.options;
            while (option-- && label) {
                label = strchr(label, '\n');
                if (label) ++label;
            }
            if (label) {
                const char* end = strchr(label, '\n');
                snprintf(number, sizeof(number), "%.*s", end ? int(end - label) : int(strlen(label)), label);
                return;
            }
        }
        const float value = p.min + (p.max - p.min) * powf(position, p.skew > 0 ? 1.0f / p.skew : 1.0f);
        snprintf(number, sizeof(number), "%.*f %s", constrain(p.decimals, 0, 3), value, p.unit);
    } else if (editSlot == 3) {
        constexpr float unity = 0.66212219f;
        if (i == 0) snprintf(number, sizeof(number), "%.1f dB", position <= unity ?
            position / unity * 96 - 96 : (position - unity) / (1 - unity) * 12);
        if (i == 1) snprintf(number, sizeof(number), "%.0f Hz", 20 + 780 * position);
        if (i == 2) snprintf(number, sizeof(number), "%.0f Hz", 1000 + 19000 * position);
    } else {
        const int raw = lroundf(position * 255);
        if (i == 5) snprintf(number, sizeof(number), "%.1f dB", raw <= 128 ?
            raw / 128.0f * 24 - 24 : (raw - 128) / 127.0f * 12);
        else snprintf(number, sizeof(number), "%d / 255", raw);
    }
}

void draw() {
    panel::View v;
    v.page = activePage();
    v.link = transport::status();
    v.connected = connected;
    v.locked = stageLock;
    v.modified = modified();
    v.now = millis();
    v.footswitch = resolvedFootswitch();
    v.presetSwitchColor = presetSwitchColor();
    memcpy(v.assignments, details.assignments, sizeof(v.assignments));
    v.assignmentsKnown = detailsKnown;
    v.fourPresetMode = details.fourPresetMode;
    v.assignmentTarget = assignmentTarget;
    v.saveOptions = renameOptions;
    for (int i = 0; i < 2; ++i) {
        const int slot = i + 2;
        const int index = i ? details.cabinet : captureIndex(details);
        const auto* name = i ? details.cabinetName : details.captureName;
        const bool loading = selectorAwaiting[i] || (presetMutationPending && pendingSlot == slot);
        auto& label = resourceLabels[i];
        if (loading) strlcpy(label, "A sincronizar...", sizeof(label));
        else if (!*name && index) snprintf(label, sizeof(label), "%s %02d", i ? "IR" : "CAP", index);
        else if (!*name) label[0] = 0;
        if (i) v.ir = !loading && *name ? name : label;
        else v.capture = !loading && *name ? name : label;
    }
    if (operation == Operation::Save || operation == Operation::Copy) {
        if (phase == Phase::Writing || phase == Phase::Verifying) v.save = panel::SaveState::Writing;
    }
    const bool waitingForReconnect = !connected && interrupted.modified &&
        device::sameStable(bluetooth.saved.identity, interrupted.identity);
    if (v.save != panel::SaveState::Writing) {
        if (recentlySaved && v.now - savedAt < 1000) v.save = panel::SaveState::Saved;
        else if ((sameInterruptedPreset() || waitingForReconnect) && interrupted.error) v.save = panel::SaveState::Error;
        else if (v.modified || waitingForReconnect) v.save = panel::SaveState::Dirty;
    }
    v.preset = preset;
    v.name = preset >= 0 ? names[preset] : "";
    v.bank = detailsKnown ? details.bank : 0;
    for (int i = 0; i < 7; ++i) {
        v.slots[i].state = slotState(i);
        v.slots[i].name = slotName(i);
        if (i != 2 && i != 3)
            v.slots[i].art = v.slots[i].state == panel::State::Empty ? "empty" : modelArt(modelFor(i));
    }
    v.tunerValid = tunerMode && connected && pitch.valid && v.now - pitch.receivedAt < tunerPrefs.timeout;
    v.note = pitch.note;
    v.cents = pitch.cents;
    v.tunerTolerance = tunerPrefs.tolerance / 10.0f;
    v.centered = v.tunerValid && (pitch.centeredKnown ? pitch.centered : fabsf(pitch.cents) <= v.tunerTolerance);
    tunerDisplay.tick(v.now, v.note, v.cents, v.tunerValid, v.centered, tunerPrefs.smoothing, tunerPrefs.speed * panel::ui::StrobeRate / 100.0f);
    v.visualCents = tunerDisplay.needle;
    v.strobePhase = tunerDisplay.phase;
    v.tunerDisplay = tunerPrefs.mode;
    v.tunerFlags = tunerPrefs.flags;
    v.tunerSmoothing = tunerPrefs.smoothing;
    v.tunerSpeed = tunerPrefs.speed;
    v.tunerTimeout = tunerPrefs.timeout;
    v.tunerNormal = tunerPrefs.colors[0] ? tunerColors[0][tunerPrefs.colors[0]] : 0;
    v.tunerGreen = tunerPrefs.colors[1] ? tunerColors[1][tunerPrefs.colors[1]] : 0;
    v.tunerRed = tunerPrefs.colors[2] ? tunerColors[2][tunerPrefs.colors[2]] : 0;
    v.hz = referenceHz;
    v.muted = muted;
    v.names = names;
    v.namesKnown = namesKnown;
    v.firstPreset = firstPreset;
    v.firstParam = firstParam;
    v.paramCount = editorCount();
    v.message = message;
    v.confirmTitle = operation == Operation::Assign ? "CONFIRMAR ATRIBUICAO" : operation == Operation::Load ? "CONFIRMAR MUDANCA" :
                     operation == Operation::Rename ? "CONFIRMAR RENAME" :
                     operation == Operation::Discard ? "CONFIRMAR RESTAURO" : "CONFIRMAR GRAVACAO";
    v.pendingName = v.page == Page::Alias ? aliasDraft : pendingName;
    v.bluetooth = &bluetooth;
    v.selected = selectedDevice;
    v.firstDevice = firstDevice;
    v.brightness = brightness;
    v.calibrationStep = calibrationStep;
    char numeric[6][28] = {};
    char heading[96];
    if (v.page == Page::Parameters && editSlot >= 0) {
        v.editSlot = editSlot;
        v.heading = editSlot == 2 ? v.capture : editSlot == 3 ? v.ir : slotName(editSlot);
        const auto* model = modelFor(editSlot);
        for (unsigned row = 0; row < 6 && firstParam + row < v.paramCount; ++row) {
            const unsigned i = firstParam + row;
            parameterLabel(i, numeric[row]);
            v.params[row].label = model ? model->params[i].name : editSlot == 2 ? captureLabels[i] : cabinetLabels[i];
            v.params[row].number = numeric[row];
            v.params[row].position = values[i];
            if (model && model->params[i].kind == NANO_PARAM_ENUM)
                v.parameterKinds[row] = model->params[i].option_count == 2 ? 2 : 1;
        }
    } else if (v.page == Page::SystemSettings) {
        snprintf(heading, sizeof(heading), "NeoCortex v%s · HEAP %u KiB · ESP32", Version, ESP.getFreeHeap()/1024);
        v.message = heading;
    } else if (v.page == Page::Selection && selectionSlot >= 0) {
        v.heading = selectionSlot == 2 ? "NEURAL CAPTURE" : selectionSlot == 3 ? "CABINET / IR" : "MODELO FX";
        bool available = false;
        for (unsigned i = 0; i < 5; ++i) available |= (v.choices[i] = choiceName(firstChoice + i)) != nullptr;
        if (!available) v.message = stateDue || stateDeadline ? "A ler slots do Nano Cortex" : "Sem slots disponiveis nesta pagina";
    } else if (v.page == Page::Confirm || v.page == Page::Save) {
        const int index = v.page == Page::Confirm ? target : preset;
        if (index >= 0) snprintf(heading, sizeof(heading), "%02d  %s", index + 1, names[index]);
        else strlcpy(heading, "Preset indisponivel", sizeof(heading));
        v.heading = heading;
    }
    v.touching = calibrated && touchDown && !touchConsumed && touchPage == v.page;
    v.touchStart = touchStart;
    v.touchNow = touchLast;
    const uint32_t start = micros();
    panel::render(v);
    if (isTunerPage(v.page)) {
        ++tunerFrames;
        tunerPaintMax = max(tunerPaintMax, uint32_t(micros() - start));
        if (v.tunerValid && tunerFrameAt != pitch.receivedAt) {
            tunerFrameAt = pitch.receivedAt;
            tunerLatencyMax = max(tunerLatencyMax, uint32_t(millis() - pitch.receivedAt));
        }
    }
}

void bluetoothSerial(const char* line) {
    transport::deviceView(bluetooth);
    if (!strcmp(line, "scan")) transport::manage(DeviceAction::Scan);
    else if (!strcmp(line, "disconnect")) transport::manage(DeviceAction::Disconnect);
    else if (!strcmp(line, "release")) transport::manage(DeviceAction::Release);
    else if (!strcmp(line, "auto")) transport::manage(DeviceAction::AutoReconnect);
    else if (!strcmp(line, "forget confirm")) transport::manage(DeviceAction::Forget);
    else if (!strcmp(line, "connect")) transport::manage(DeviceAction::Connect, {}, nullptr, true);
    else if (!strncmp(line, "connect ", 8)) {
        char* end;
        const long number = strtol(line + 8, &end, 10);
        if (*end || number < 1 || size_t(number) > bluetooth.count) {
            Serial.println("BLE indice indisponivel");
            return;
        }
        transport::manage(DeviceAction::Connect, bluetooth.found[number - 1].address);
    } else if (!strncmp(line, "alias ", 6)) {
        transport::manage(DeviceAction::Alias, {}, line + 6);
    } else if (!strcmp(line, "list")) {
        if (device::stable(bluetooth.saved.identity)) {
            char address[18];
            device::format(bluetooth.saved.identity, address);
            Serial.printf("BLE ASSOCIADO %s tipo=%s bond=%u alias=\"%s\" serial=%s\n",
                          address, device::kindName(bluetooth.saved.identity), bluetooth.saved.bonded,
                          bluetooth.saved.alias, bluetooth.saved.serial[0] ? bluetooth.saved.serial : "indisponivel");
        } else Serial.println("BLE SEM ASSOCIACAO");
        Serial.printf("BLE auto=%u release=%u ligado=%u procura=%u encontrados=%u | %s\n",
                      bluetooth.saved.autoReconnect, bluetooth.saved.released, bluetooth.connected,
                      bluetooth.scanning, unsigned(bluetooth.count), bluetooth.message);
        for (size_t i = 0; i < bluetooth.count; ++i) {
            const auto& d = bluetooth.found[i];
            char address[18];
            device::format(d.address, address);
            Serial.printf("BLE %u | %s | %s | %d dBm | %s\n",
                          unsigned(i + 1), d.name, address, d.rssi, device::kindName(d.address));
        }
    } else {
        Serial.println("bt scan | list | connect [n] | disconnect | forget confirm | auto | release | alias <nome>");
    }
}

void serialCommand(const char* line) {
    if (!strncmp(line, "bt ", 3)) return bluetoothSerial(line + 3);
    if (!strcmp(line, "status")) {
        unsigned nameCount = 0;
        if (namesKnown) for (const auto& name : names) nameCount += name[0] != 0;
        Serial.printf("STATUS v%s BLE=%d ligacoes=%u preset=%02d nome=\"%s\" bancoCAP=%u FX=%02x dados=%u lock=%u RX2=%u RX29=%u RX127=%u RX128=%u nomes=%u tela=%u heap=%u min=%u largest=%u\n",
            Version, connected, linkGeneration, preset + 1, preset >= 0 ? names[preset] : "", details.bank,
            details.enabled, transport::received(), stageLock, count2, count29, count127, count128, nameCount, unsigned(activePage()),
            ESP.getFreeHeap(), ESP.getMinFreeHeap(), heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    } else if (!strcmp(line, "tuner stats")) {
        Serial.printf("TUNER frames=%u paintMaxUs=%u notifyDeltaMs=%u dispatchMaxMs=%u mode=%d valid=%d\n",
            tunerFrames, tunerPaintMax, tunerPeriod, tunerLatencyMax, tunerMode, tunerMode && pitch.valid);
    } else if (!strcmp(line, "footswitches")) {
        Serial.printf("FOOTSWITCH mode=%u loaded=%02d active=%d slots=%d,%d,%d,%d\n",
                      detailsKnown ? details.fourPresetMode ? 4 : 2 : 0, preset + 1, resolvedFootswitch(),
                      details.assignments[0]+1, details.assignments[1]+1, details.assignments[2]+1, details.assignments[3]+1);
    } else if (!strcmp(line, "pedalboard")) {
        Serial.printf("PEDALBOARD preset=%02d footswitch=%d dirty=%u capture=\"%s\" ir=\"%s\"\n",
                      preset + 1, resolvedFootswitch(), modified(), details.captureName, details.cabinetName);
        for (int i = 0; i < 7; ++i)
            Serial.printf("SLOT %d state=%u name=\"%s\"\n", i, unsigned(slotState(i)), slotName(i));
    } else if (!strcmp(line, "state")) {
        if (phase == Phase::Idle) scheduleState(true, 1);
    } else if (!strcmp(line, "lcdid")) {
        panel::identify();
    } else if (!strcmp(line, "calibrate")) {
        if (phase == Phase::Idle) beginCalibration();
    } else if (!strcmp(line, "trace on") || !strcmp(line, "trace off")) {
        trace = !strcmp(line, "trace on");
    } else if (!strcmp(line, "touch")) {
        Serial.printf("TOUCH calibrated=%u raw=%d,%d x=%d y=%d\n", calibrated,
                      rawLast.x, rawLast.y, touchLast.x, touchLast.y);
    } else {
        Serial.println("Comandos: status | pedalboard | state | lcdid | calibrate | touch | trace on/off | bt help");
    }
}

void pollSerial() {
    static char line[80];
    static unsigned length;
    while (Serial.available()) {
        const int ch = Serial.read();
        if (ch == '\r' || ch == '\n') {
            if (length) {
                line[length] = 0;
                serialCommand(line);
                length = 0;
            }
        } else if (length + 1 < sizeof(line) && ch >= 32) {
            line[length++] = ch;
        }
    }
}

}

void setup() {
    Serial.begin(115200);
    Serial.printf("\nNEOCORTEX v%s | ESP32 rev %u | %u MHz | flash %u B\n",
                  Version, ESP.getChipRevision(), ESP.getCpuFreqMHz(), ESP.getFlashChipSize());
    panel::begin();
    prefsReady = prefs.begin("neocortex", false);
    if (prefsReady) {
        brightness = constrain(prefs.getUChar("bright", 85), 10, 100);
        if (prefs.getBytesLength("fs-cache") == sizeof(footswitchCache))
            prefs.getBytes("fs-cache", &footswitchCache, sizeof(footswitchCache));
        if (footswitchCache.version != 1 || footswitchCache.slot < 0 || footswitchCache.slot >= 4 ||
            footswitchCache.preset < 0 || footswitchCache.preset >= nano::PresetCount ||
            !device::stable(footswitchCache.identity)) footswitchCache = {};
        TunerPrefs stored;
        if (prefs.getBytesLength("tuner-ui") == sizeof(stored) &&
            prefs.getBytes("tuner-ui", &stored, sizeof(stored)) == sizeof(stored) && stored.version == 1 &&
            stored.mode < 3 && stored.flags <= 15 && stored.smoothing <= 5 && stored.speed >= 1 && stored.speed <= 10 &&
            stored.tolerance >= 5 && stored.tolerance <= 50 && stored.timeout >= 250 && stored.timeout <= 1500 &&
            stored.colors[0] < 4 && stored.colors[1] < 4 && stored.colors[2] < 4) tunerPrefs = stored;
        if (prefs.isKey("touch") && prefs.getBytesLength("touch") == sizeof(calibration)) {
            calibrated = prefs.getBytes("touch", &calibration, sizeof(calibration)) == sizeof(calibration) &&
                         abs(calibration.xRight - calibration.xLeft) > 1600 &&
                         abs(calibration.yBottom - calibration.yTop) > 1200;
        }
    }
    panel::brightness(brightness);
    touch::begin();
    if (!calibrated) Serial.println("TOUCH manter premido 1 segundo para iniciar calibracao");
    transport::begin();
    transport::deviceView(bluetooth);
    pairingOnboarding = !device::stable(bluetooth.saved.identity);
    if (pairingOnboarding) {
        page = Page::Bluetooth;
        selectedDevice = {};
        transport::manage(DeviceAction::Scan);
        pairingScanAt = millis() + 7000;
    }
    Serial.println("STAGE LOCK ativo no arranque");
}

void loop() {
    updateLink();
    transport::deviceView(bluetooth);
    if (pairingOnboarding) {
        if (connected && device::stable(bluetooth.saved.identity)) {
            pairingOnboarding = false;
            page = Page::Performance;
            message = "Nano Cortex emparelhado";
        } else if (page == Page::Bluetooth && !device::stable(bluetooth.saved.identity) &&
                   !bluetooth.saved.released && selectedDevice.type == 0xff && !bluetooth.scanning &&
                   int32_t(millis() - pairingScanAt) >= 0) {
            transport::manage(DeviceAction::Scan);
            pairingScanAt = millis() + 7000;
        }
    }
    if (connected) {
        if (transport::overflow()) {
            pitch.valid = false;
            if (modified()) retainChanges(false);
            if (phase != Phase::Idle) finish(operation, "SINCRONIZACAO INTERROMPIDA");
            updatePreset(-1);
            activeEpoch = stateDeadline = lastPhysicalPresetAt = 0;
            transport::setUserContext(0);
            scheduleState(true);
        }
        processResults();
        nano::Event e;
        while (transport::read(e)) event(e);
    }
    pollTouch();
    pollSliders();
    pollParameterVerification();
    pollState();
    pollSerial();
    if (millis() - lastFrame >= 30) {
        draw();
        lastFrame = millis();
    }
    vTaskDelay(1);
}
