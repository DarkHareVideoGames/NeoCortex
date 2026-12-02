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
#include "Transport.h"
#include "fx_models.h"

namespace {

using panel::Page;
using panel::Point;
using panel::Rect;
using transport::Access;
using transport::DeviceAction;

constexpr uint32_t TunerExpiryMs = 750;
constexpr uint32_t SliderIntervalMs = 60;
constexpr uint32_t RequestTimeoutMs = 8000;
constexpr const char* Version = "0.2";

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

bool connected, modeKnown, tunerMode;
unsigned linkGeneration, count127, count128, count29, count2;
bool trace;
nano::Event pitch;
float referenceHz;
int8_t muted = -1;
int preset = -1;
nano::PresetDetails details;
bool detailsKnown, namesKnown;
uint8_t lastCapture, lastCabinet;
nano::PresetNames names;

uint32_t stateDue, stateDeadline, stateAskedAt, lastPhysicalPresetAt;
bool stateFull;
uint8_t initialRetries;
int8_t loadTarget = -1;
uint8_t firstPreset;

enum class Operation : uint8_t { None, Save, Copy, Rename, Load };
enum class Phase : uint8_t { Idle, Confirm, Writing, Verifying };
Operation operation = Operation::None;
Phase phase = Phase::Idle;
int8_t target = -1, source = -1;
uint16_t activeToken, tokenCounter;
uint32_t operationDeadline;
bool renameAccepted;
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
uint16_t tunerToken;
bool requestedTunerMode;
uint32_t lastTunerModeAt, tunerAskedAt;

bool touchDown;
Point touchStart{}, touchLast{}, rawLast{};
uint32_t downAt, lastContact, lastFrame;
bool touchDragged;

bool allowUser() { return connected && !stageLock; }

uint16_t nextToken() {
    if (++tokenCounter == 0) ++tokenCounter;
    return tokenCounter;
}

int fxIndex(int slot) { return slot < 2 ? slot : slot - 2; }

const nano_fx_model_t* modelFor(int slot) {
    if (slot < 0 || slot == 2 || slot == 3 || slot > 6) return nullptr;
    const auto id = details.models[fxIndex(slot)];
    for (unsigned i = 0; id && i < NANO_FX_MODEL_COUNT; ++i) {
        if (NANO_FX_MODELS[i].type == id) return &NANO_FX_MODELS[i];
    }
    return nullptr;
}

const char* slotName(int slot) {
    if (slot == 2) return details.captureName[0] ? details.captureName : "Capture";
    if (slot == 3) return details.cabinetName[0] ? details.cabinetName : "Cabinet";
    const auto* model = modelFor(slot);
    return model ? model->name : "Modelo indisponivel";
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
    if (!details.models[fx]) return State::Empty;
    if (!details.bypassKnown) return State::Unknown;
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
    // Keep an outstanding read associated with its original slot until it answers or times out.
}

void updatePreset(int index) {
    if (index == preset) return;
    preset = index;
    detailsKnown = false;
    details = {};
    lastCapture = lastCabinet = 0;
    abandonEditor();
    if (page == Page::Parameters || page == Page::Name || page == Page::Confirm) page = Page::Performance;
}

void finish(Operation op, const char* result) {
    operation = Operation::None;
    phase = Phase::Idle;
    message = result;
    page = op == Operation::Load ? Page::Performance : Page::Save;
    Serial.println(result);
}

void adoptState(const nano::Event& e) {
    ++count2;
    const bool expected = stateDeadline != 0;
    if (expected) stateDeadline = 0;
    if (e.hz >= 400 && e.hz <= 480) referenceHz = e.hz;
    muted = e.muted;
    // An older reply can arrive after a physical or pending preset change.
    const bool current = (loadTarget < 0 || e.presetIndex == loadTarget) &&
        (!lastPhysicalPresetAt || e.presetIndex == preset ||
         (expected && int32_t(stateAskedAt - lastPhysicalPresetAt) >= 0));
    if (current) {
        transport::setUserContext(e.presetEpoch);
        updatePreset(e.presetIndex);
        details = e.details;
        if (details.capture && details.bank) lastCapture = 5 * (details.bank - 1) + details.capture;
        if (details.cabinet) lastCabinet = details.cabinet;
        detailsKnown = true;
        if (loadTarget == preset) loadTarget = -1;
        if (editSlot == 2 && editPreset == preset && !changedParams && !sliderPending && !parameterToken) {
            for (unsigned i = 0; i < 6; ++i) values[i] = originals[i] = details.controls[i] / 255.0f;
        }
    }
    Serial.printf("RX 2 preset=%02u nome=\"%s\" banco=%u capture=%u cab=%u FX=%02x dirty=%u bytes=%u nomes=%u\n",
                  e.presetIndex + 1, e.presetName, e.details.bank, e.details.capture, e.details.cabinet,
                  e.details.enabled, e.details.dirty, unsigned(e.bodyLength), e.hasNames);

    if (phase != Phase::Verifying || !expected) return;
    if (operation == Operation::Load && e.presetIndex == target) finish(operation, "PRESET CARREGADO");
    if (operation == Operation::Save && e.presetIndex == source) {
        finish(operation, e.details.dirty ? "GRAVACAO NAO CONFIRMADA" : "SAVED");
    }
    if ((operation == Operation::Copy || operation == Operation::Rename) && e.hasNames) {
        if (operation == Operation::Rename && !renameAccepted) return;
        const bool ok = namesKnown && !strcmp(names[target], pendingName);
        finish(operation, ok ? (operation == Operation::Copy ? "SAVED" : "RENAMED") : "NOME NAO CONFIRMADO");
    }
}

void event(const nano::Event& e) {
    if (!e.valid) {
        if (e.type == nano::StateResponse) Serial.printf("RX 2 invalido (%u bytes)\n", unsigned(e.bodyLength));
        return;
    }
    switch (e.type) {
        case nano::StateResponse:
            if (e.hasNames && transport::takeCatalogue(names)) namesKnown = true;
            adoptState(e);
            break;
        case nano::PresetChange: {
            transport::setUserContext(e.presetEpoch);
            ++count29;
            lastPhysicalPresetAt = e.receivedAt;
            updatePreset(e.presetIndex);
            modeKnown = true;
            tunerMode = false;
            pitch.valid = false;
            loadTarget = -1;
            const uint8_t ack[] = {0x20, 1};
            transport::send(nano::PresetAck, ack, sizeof(ack), Access::Protocol);
            scheduleState(false, 280);
            if (phase == Phase::Confirm || (phase != Phase::Idle && operation != Operation::Load &&
                (source != preset || operation == Operation::Save))) {
                finish(operation, "PRESET MUDOU - CONFIRMACAO CANCELADA");
                page = Page::Performance;
            }
            if (operation == Operation::Load && phase == Phase::Verifying && preset == target) finish(operation, "PRESET CARREGADO");
            Serial.printf("RX 29 preset=%02d nome=\"%s\"\n", preset + 1, names[preset]);
            break;
        }
        case nano::PresetAck:
            if (operation == Operation::Load && phase != Phase::Idle && !e.ok) {
                loadTarget = -1;
                finish(operation, "PRESET RECUSADO");
            }
            break;
        case nano::TunerMode: {
            ++count127;
            const bool wasTuner = tunerMode;
            modeKnown = true;
            lastTunerModeAt = e.receivedAt;
            tunerMode = e.mode == 1;
            pitch.valid = false;
            if (e.hz >= 400 && e.hz <= 480) referenceHz = e.hz;
            muted = e.muted >= 0 ? e.muted : tunerMode ? 0 : muted;
            if (!tunerMode && wasTuner) page = Page::Performance;
            Serial.printf("RX 127 modo=%d mute=%d ref=%.1f\n", e.mode, muted, referenceHz);
            break;
        }
        case nano::TunerMetering:
            ++count128;
            pitch = e;
            pitch.valid = e.note[0] != 0;
            if (!modeKnown && pitch.valid) tunerMode = true;
            if (trace || count128 <= 4 || count128 % 50 == 0) {
                Serial.printf("RX 128 #%u nota=%s cents=%+.2f centrado=%u\n",
                              count128, e.note, e.cents, e.centered);
            }
            break;
        case nano::DirtyChanged:
            details.dirty = e.details.dirty;
            break;
        case nano::FxResponse:
        case nano::CabResponse:
            if (parameterRequestSlot < 0 ||
                (e.type == nano::CabResponse) != (parameterRequestSlot == 3) ||
                (e.slot >= 0 && e.type == nano::FxResponse && e.slot != fxIndex(parameterRequestSlot))) break;
            if (editSlot == parameterRequestSlot && editPreset == preset && e.count) {
                valueCount = e.count;
                memcpy(values, e.parameters, sizeof(values));
                memcpy(originals, e.parameters, sizeof(originals));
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
        case nano::Value: case nano::Selector: case nano::Bypass: case nano::FxType:
        case nano::FxValue: case nano::CabSetting:
            if (!parameterToken && !sliderPending && (e.type != nano::FxValue && e.type != nano::CabSetting)) {
                scheduleState(false, 250);
            }
            break;
        default: break;
    }
}

void updateLink() {
    const bool now = transport::connected();
    const unsigned generation = transport::generation();
    if (connected == now && generation == linkGeneration) return;
    connected = now;
    transport::setUserContext(0);
    linkGeneration = generation;
    preset = -1;
    namesKnown = detailsKnown = false;
    memset(names, 0, sizeof(names));
    details = {};
    pitch = {};
    modeKnown = tunerMode = false;
    muted = -1;
    referenceHz = 0;
    lastCapture = lastCabinet = initialRetries = 0;
    count29 = 0;
    stateDue = stateDeadline = stateAskedAt = lastPhysicalPresetAt = 0;
    stateFull = false;
    parameterRequestSlot = -1;
    parameterToken = tunerToken = 0;
    lastTunerModeAt = 0;
    loadTarget = -1;
    abandonEditor();
    if (phase != Phase::Idle) finish(operation, "LIGACAO INTERROMPIDA");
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
            }
        }
        if (phase != Phase::Writing || r.token != activeToken) continue;
        if (!r.ok) {
            loadTarget = -1;
            finish(operation, "ESCRITA BLE RECUSADA");
            continue;
        }
        phase = Phase::Verifying;
        if (operation == Operation::Rename && !renameAccepted) continue;
        scheduleState(operation == Operation::Copy || operation == Operation::Rename, 450);
    }
    if (parameterRequestSlot >= 0 && int32_t(millis() - parameterDeadline) >= 0) parameterRequestSlot = -1;
    if ((phase == Phase::Writing || phase == Phase::Verifying) && int32_t(millis() - operationDeadline) >= 0) {
        loadTarget = -1;
        finish(operation, "OPERACAO NAO CONFIRMADA");
    }
}

void openBrowser() {
    browserReturn = page;
    firstPreset = constrain(preset - 2, 0, 59);
    page = Page::Browser;
}

void requestLoad(int index, bool confirmed = false) {
    if (!allowUser() || !detailsKnown || index < 0 || index >= 64 ||
        (phase != Phase::Idle && !confirmed)) return;
    if (index == preset) {
        page = Page::Performance;
        return;
    }
    if (details.dirty && !confirmed) {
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
    const size_t size = command::preset(index, details.assignments, payload);
    activeToken = nextToken();
    if (!transport::send(nano::PresetChange, payload, size, Access::User, activeToken)) return;
    loadTarget = index;
    target = index;
    source = preset;
    operation = Operation::Load;
    phase = Phase::Writing;
    operationDeadline = millis() + 9000;
    page = Page::Performance;
}

void toggleSlot(int slot) {
    if (!allowUser() || !detailsKnown || phase != Phase::Idle) return;
    const auto state = slotState(slot);
    if (state != panel::State::On && state != panel::State::Off) return;
    const bool on = state == panel::State::On;
    bool sent = false;
    if (slot == 2 || slot == 3) {
        if (!on && !(slot == 2 ? lastCapture : lastCabinet)) return;
        const uint8_t selector = slot == 3 ? 3 : on ? 1 : 4;
        const uint8_t value = on ? 0 : slot == 3 ? lastCabinet : lastCapture - 1;
        const uint8_t payload[] = {0x18, selector, 0x20, value};
        sent = transport::send(nano::Selector, payload, sizeof(payload), Access::User);
    } else {
        const uint8_t payload[] = {8, 1, 0x18, uint8_t(4 + fxIndex(slot)), 0x20, uint8_t(on)};
        sent = transport::send(nano::Bypass, payload, sizeof(payload), Access::User);
    }
    if (sent) scheduleState();
}

void openEditor(int slot) {
    if (!allowUser() || !detailsKnown || phase != Phase::Idle || parameterRequestSlot >= 0 || parameterToken ||
        sliderPending) return;
    if (slotState(slot) != panel::State::On) return;
    if (slot != 2 && slot != 3 && !modelFor(slot)) return;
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
    const uint8_t fx[] = {8, 3, 0x18, uint8_t(fxIndex(slot))};
    const uint8_t cab[] = {0x18, 0, 0x20, uint8_t(details.cabinet - 1)};
    if (transport::send(slot == 3 ? nano::CabRead : nano::FxRead, slot == 3 ? cab : fx, 4, Access::Read)) {
        parameterRequestSlot = slot;
        parameterDeadline = millis() + 3500;
    }
}

unsigned editorCount() {
    const auto* model = modelFor(editSlot);
    return model ? min(unsigned(model->param_count), unsigned(valueCount)) : valueCount;
}

void setSlider(unsigned row, int x) {
    if (!allowUser() || reverting || editPreset != preset || row >= 3 || phase != Phase::Idle) return;
    const unsigned i = firstParam + row;
    if (i >= editorCount()) return;
    float value = constrain((x - 15) / 289.0f, 0.0f, 1.0f);
    const auto* model = modelFor(editSlot);
    if (model && model->params[i].kind == NANO_PARAM_ENUM && model->params[i].option_count > 1) {
        const auto steps = model->params[i].option_count - 1;
        value = roundf(value * steps) / steps;
    }
    if (fabsf(value - values[i]) < 0.003f) return;
    values[i] = value;
    sliderPending |= 1u << i;
    changedParams |= 1u << i;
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
    sliderAt = millis();
}

void confirmSave(Operation op, int index) {
    if (index < 0 || !allowUser()) return;
    source = preset;
    target = index;
    operation = op;
    phase = Phase::Confirm;
    message = op == Operation::Rename ? "Confirmar mudanca de nome?" : "Confirmar substituicao deste preset?";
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
        sliderPending || parameterToken) return;
    if (operation == Operation::Load) return requestLoad(target, true);
    if (!namesKnown || !validName(target) || !detailsKnown) return;
    // A normal save is verifiable when the Nano reports a dirty preset before the write.
    if (operation == Operation::Save && !details.dirty) {
        finish(operation, "SEM ALTERACOES POR GRAVAR");
        return;
    }
    const bool rename = operation == Operation::Rename;
    uint8_t payload[nano::MaxCommand];
    const size_t n = command::name(target, pendingName, rename, payload);
    activeToken = nextToken();
    if (!n || !transport::send(rename ? nano::Rename : nano::SavePreset, payload, n, Access::User, activeToken)) return;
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

Page activePage() {
    if (tunerMode && page != Page::Calibrate && page != Page::Settings &&
        page != Page::Bluetooth && page != Page::Alias) return Page::Tuner;
    return page;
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

void click(Point p, uint32_t held) {
    const Page current = activePage();
    const auto hit = panel::ui::hit(current, p);
    using panel::ui::Action;
    if (hit.action == Action::EffectToggle && current == Page::Performance) {
        toggleSlot(hit.arg);
        return;
    }
    p = panel::ui::target(current, hit);
    if (p.x < 0) return;
    const int key = footerHit(p);
    if (p.y < 36 && current != Page::Calibrate && phase == Phase::Idle) {
        message = "";
        page = Page::Settings;
        return;
    }
    switch (current) {
        case Page::Performance:
            if (p.y >= 57 && p.y < 142) return openBrowser();
            if (key == 0 || key == 1) requestLoad((preset + (key == 0 ? 63 : 1)) % 64);
            if (key == 2) page = Page::Signal;
            if (key == 3) {
                // Initial entry requests audible tuning. Later adjustments use reported settings.
                tunerCommand(true, referenceHz, false);
            }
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
            if (key == 0) page = browserReturn;
            if (key == 1) firstPreset = max(0, firstPreset - 5);
            if (key == 2) firstPreset = min(59, firstPreset + 5);
            for (int row = 0; row < 5; ++row) {
                if (!panel::listRow(row).contains(p)) continue;
                const int index = firstPreset + row;
                if (operation == Operation::Copy && browserReturn == Page::Save) {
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
            if (key == 3 && allowUser()) { page = Page::Save; message = ""; }
            for (int slot = 0; slot < 7; ++slot) {
                if (!panel::chainRow(slot).contains(p)) continue;
                if (held >= 500) openEditor(slot);
                else toggleSlot(slot);
            }
            break;
        case Page::Parameters:
            if (key == 0 && !sliderPending && !parameterToken) {
                abandonEditor();
                page = Page::Signal;
            }
            if (key == 1 && allowUser() && changedParams) {
                memcpy(values, originals, sizeof(values));
                sliderPending = changedParams;
                reverting = true;
            }
            if (key == 2 && editorCount() > 3) firstParam = firstParam + 3 < editorCount() ? firstParam + 3 : 0;
            if (key == 3 && allowUser() && !sliderPending && !parameterToken) {
                abandonEditor();
                page = Page::Save;
                message = "";
            }
            break;
        case Page::Save:
            if (key == 0) { operation = Operation::None; page = Page::Signal; }
            if (key == 1 && allowUser() && namesKnown && preset >= 0 && names[preset][0]) {
                strlcpy(pendingName, names[preset], sizeof(pendingName));
                confirmSave(Operation::Save, preset);
            }
            if (key == 2 && allowUser() && namesKnown) {
                operation = Operation::Copy;
                openBrowser();
            }
            if (key == 3 && allowUser() && namesKnown && preset >= 0) {
                operation = Operation::Rename;
                target = preset;
                // Start blank so the on-screen ASCII keyboard never splits UTF-8.
                pendingName[0] = 0;
                page = Page::Name;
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
                if (validName(target)) confirmSave(operation, target);
                else message = "4+ carateres, nome unico, sem espacos nas pontas";
            }
            break;
        }
        case Page::Confirm:
            if (key == 0 && phase == Phase::Confirm) {
                page = operation == Operation::Load ? Page::Performance : Page::Save;
                operation = Operation::None;
                phase = Phase::Idle;
                message = "";
            }
            if (key == 3) commit();
            break;
        case Page::Settings:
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
            downAt = now;
            touchDragged = false;
        }
        if (abs(touchStart.y - p.y) >= 14 || abs(touchStart.x - p.x) >= 14) touchDragged = true;
        if (calibrated) {
            using panel::ui::Action;
            const auto hit = panel::ui::hit(activePage(), touchStart);
            if (hit.action == Action::ParameterAdjust) setSlider(hit.arg, sliderX(p, hit.rect, 15, 289));
            if (hit.action == Action::SettingsBrightness) setBrightness(sliderX(p, hit.rect, 72, 231));
        }
        return;
    }
    if (!touchDown || now - lastContact < 35) return;
    touchDown = false;
    const auto held = lastContact - downAt;
    if (held < 30) return;
    if (page == Page::Calibrate) return calibrationTap(rawLast);
    if (!calibrated) {
        if (held >= 1000) beginCalibration();
        return;
    }
    using panel::ui::Action;
    if (panel::ui::hit(activePage(), touchStart, Action::PresetSwipe).action == Action::PresetSwipe &&
        abs(touchStart.y - touchLast.y) >= 18) {
        int delta = (touchStart.y - touchLast.y) / 20;
        if (!delta) delta = touchStart.y > touchLast.y ? 1 : -1;
        firstPreset = constrain(firstPreset + delta, 0, 59);
        return;
    }
    if (panel::ui::hit(activePage(), touchStart).action == Action::SettingsBrightness) return saveBrightness();
    if (!touchDragged) click(touchLast, held);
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
    v.modified = details.dirty || changedParams;
    v.preset = preset;
    v.name = preset >= 0 ? names[preset] : "";
    v.bank = detailsKnown ? details.bank : 0;
    for (int i = 0; i < 7; ++i) {
        v.slots[i].state = slotState(i);
        v.slots[i].name = slotName(i);
    }
    v.tunerValid = connected && pitch.valid && millis() - pitch.receivedAt < TunerExpiryMs;
    v.note = pitch.note;
    v.cents = pitch.cents;
    v.centered = pitch.centered || (v.tunerValid && fabsf(pitch.cents) <= 2.0f);
    v.hz = referenceHz;
    v.muted = muted;
    v.names = names;
    v.namesKnown = namesKnown;
    v.firstPreset = firstPreset;
    v.firstParam = firstParam;
    v.paramCount = editorCount();
    v.message = message;
    v.confirmTitle = operation == Operation::Load ? "CONFIRMAR MUDANCA" :
                     operation == Operation::Rename ? "CONFIRMAR RENAME" : "CONFIRMAR SUBSTITUICAO";
    v.pendingName = v.page == Page::Alias ? aliasDraft : pendingName;
    v.bluetooth = &bluetooth;
    v.selected = selectedDevice;
    v.firstDevice = firstDevice;
    v.brightness = brightness;
    v.calibrationStep = calibrationStep;
    char numeric[3][28] = {};
    char heading[96];
    if (v.page == Page::Parameters && editSlot >= 0) {
        v.heading = slotName(editSlot);
        const auto* model = modelFor(editSlot);
        for (unsigned row = 0; row < 3 && firstParam + row < v.paramCount; ++row) {
            const unsigned i = firstParam + row;
            parameterLabel(i, numeric[row]);
            v.params[row].label = model ? model->params[i].name : editSlot == 2 ? captureLabels[i] : cabinetLabels[i];
            v.params[row].number = numeric[row];
            v.params[row].position = values[i];
        }
    } else if (v.page == Page::Confirm || v.page == Page::Save) {
        const int index = v.page == Page::Confirm ? target : preset;
        if (index >= 0) snprintf(heading, sizeof(heading), "%02d  %s", index + 1, names[index]);
        else strlcpy(heading, "Preset indisponivel", sizeof(heading));
        v.heading = heading;
    }
    v.touching = calibrated && touchDown;
    v.touchStart = touchStart;
    v.touchNow = touchLast;
    panel::render(v);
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
        Serial.println("Comandos: status | state | lcdid | calibrate | touch | trace on/off | bt help");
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
    Serial.println("STAGE LOCK ativo no arranque");
}

void loop() {
    updateLink();
    transport::deviceView(bluetooth);
    if (connected) {
        if (transport::overflow()) {
            pitch.valid = false;
            scheduleState(true);
        }
        processResults();
        nano::Event e;
        while (transport::read(e)) event(e);
    }
    pollTouch();
    pollSliders();
    pollState();
    pollSerial();
    if (millis() - lastFrame >= 30) {
        draw();
        lastFrame = millis();
    }
    delay(5);
}
