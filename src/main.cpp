#include <Arduino.h>
#include <NimBLEDevice.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>

#include "NanoProtocol.h"
#include "Screen.h"

namespace {

constexpr uint32_t TunerExpiryMs = 750;
constexpr uint32_t ScanMs = 5000;
constexpr uint32_t RetryMs = 1500;

QueueHandle_t candidates;
QueueHandle_t incoming;
NimBLEClient* client;
NimBLERemoteCharacteristic* writer;
NimBLEScan* scan;
nano::Receiver receiver;
std::atomic<int> disconnectReason{0};
std::atomic<unsigned> dropped{0};
std::atomic<unsigned> notifications{0};
std::atomic<uint16_t> notifyHandle{0};

const char* linkText = "BLE | A INICIAR";
bool ready = false;
uint32_t retryAt;
unsigned scans;
unsigned connections;
unsigned count127, count128, valid128, count29, writes;
uint32_t last128, presetAt, lastBeforePreset;
bool waitingAfterPreset, hadMeterBeforePreset;
nano::Event reading;
int presetIndex = -1;
char presetName[nano::PresetNameSize];
bool tunerMode, modeKnown;
uint32_t stateDue, stateRequestedAt;
unsigned stateAttempts;
float referenceHz;
int8_t mute = -1;
bool traceAll = false;

class ScanCallbacks : public NimBLEScanCallbacks {
    void onResult(const NimBLEAdvertisedDevice* device) override {
        if (!device->isConnectable()) return;
        auto name = device->getName();
        for (auto& ch : name) ch = std::tolower(static_cast<unsigned char>(ch));
        if (name.find("nano cortex controller") != std::string::npos) return;
        bool matches = name.find("nano cortex") != std::string::npos;
        for (const auto service : nano::Services) {
            matches |= device->isAdvertisingService(NimBLEUUID(service));
        }
        if (!matches) return;
        const NimBLEAddress address = device->getAddress();
        xQueueSend(candidates, address.getBase(), 0);
    }
} scanCallbacks;

class ClientCallbacks : public NimBLEClientCallbacks {
    void onDisconnect(NimBLEClient*, int reason) override {
        disconnectReason.store(reason == 0 ? -1 : reason);
    }
} clientCallbacks;

int onGapEvent(ble_gap_event* gap, void*) {
    if (gap->type != BLE_GAP_EVENT_NOTIFY_RX ||
        gap->notify_rx.attr_handle != notifyHandle.load()) return 0;
    // Large ATT notifications may span a chain of NimBLE mbufs.
    static uint8_t data[514];
    auto* packet = gap->notify_rx.om;
    const size_t length = OS_MBUF_PKTLEN(packet);
    ++notifications;
    if (length > sizeof(data) || os_mbuf_copydata(packet, 0, length, data)) return 0;
    nano::Event event;
    if (receiver.ingest(data, length, millis(), event) &&
        xQueueSend(incoming, &event, 0) != pdTRUE) {
        ++dropped;
    }
    return 0;
}

bool readingFresh(uint32_t now) {
    return ready && reading.valid && now - reading.receivedAt < TunerExpiryMs;
}

void draw() {
    screen::render({linkText, ready, tunerMode, presetIndex, presetName,
                    readingFresh(millis()), reading.note, reading.cents,
                    reading.centered, referenceHz, mute});
}

void printBytes(const uint8_t* data, size_t shown, size_t total) {
    for (size_t i = 0; i < shown; ++i) Serial.printf(" %02X", data[i]);
    if (shown < total) Serial.print(" ...");
    Serial.println();
}

void prepareRetry() {
    ready = false;
    writer = nullptr;
    reading = {};
    referenceHz = 0;
    mute = -1;
    last128 = 0;
    modeKnown = tunerMode = false;
    presetIndex = -1;
    presetName[0] = 0;
    presetAt = 0;
    stateDue = stateRequestedAt = 0;
    stateAttempts = 0;
    notifyHandle.store(0);
    notifications.store(0);
    waitingAfterPreset = false;
    xQueueReset(incoming);
    xQueueReset(candidates);
    retryAt = millis() + RetryMs;
    linkText = "BLE | A AGUARDAR";
}

void connectNano(const NimBLEAddress& address) {
    scan->stop();
    linkText = "BLE | A LIGAR";
    draw();
    Serial.printf("[%lu ms] BLE candidato %s\n", millis(), address.toString().c_str());
    receiver.reset();
    xQueueReset(incoming);
    if (!client->connect(address)) {
        Serial.printf("BLE ligação falhou (erro %d)\n", client->getLastError());
        prepareRetry();
        return;
    }
    Serial.printf("BLE GATT ligado, MTU=%u, a procurar C304/C305\n", client->getMTU());

    const auto& services = client->getServices(true);
    for (const auto serviceId : nano::Services) {
        for (auto* service : services) {
            if (service->getUUID() != NimBLEUUID(serviceId)) continue;
            const auto& characteristics = service->getCharacteristics(true);
            NimBLERemoteCharacteristic* tx = nullptr;
            NimBLERemoteCharacteristic* rx = nullptr;
            for (auto* ch : characteristics) {
                if (ch->getUUID() == NimBLEUUID(nano::WriteCharacteristic) && ch->canWrite()) tx = ch;
                if (ch->getUUID() == NimBLEUUID(nano::NotifyCharacteristic) && ch->canNotify()) rx = ch;
            }
            if (!tx || !rx || !rx->getDescriptor(NimBLEUUID(uint16_t(0x2902)))) continue;
            notifyHandle.store(rx->getHandle());
            if (!rx->subscribe(true, nullptr, true) || !client->isConnected()) {
                notifyHandle.store(0);
                continue;
            }
            writer = tx;
            ready = true;
            stateDue = millis() + 300;
            ++connections;
            linkText = "BLE | LIGADO";
            Serial.printf("[%lu ms] BLE ligação #%u: %04X/C305 notificações activas. Escuta inicial.\n",
                          millis(), connections, serviceId);
            return;
        }
    }
    Serial.println("BLE configuração falhou (C304/C305 ou subscrição)");
    if (client->isConnected()) client->disconnect();
    prepareRetry();
}

void pollLink() {
    const int reason = disconnectReason.exchange(0);
    if (reason) {
        Serial.printf("[%lu ms] BLE desligado (motivo %d); nova procura automática\n", millis(), reason);
        prepareRetry();
    }
    if (ready || client->isConnected() || int32_t(millis() - retryAt) < 0) return;
    ble_addr_t address;
    if (xQueueReceive(candidates, &address, 0) == pdTRUE) {
        connectNano(NimBLEAddress(address));
    } else if (!scan->isScanning()) {
        linkText = "BLE | A PROCURAR";
        if (!scan->start(ScanMs)) {
            Serial.println("BLE não iniciou procura; nova tentativa");
            prepareRetry();
            return;
        }
        ++scans;
        if (scans == 1 || scans % 6 == 0) {
            Serial.printf("[%lu ms] BLE a procurar Nano Cortex (ciclo %u)\n", millis(), scans);
        }
    }
}

bool sendFrame(uint32_t type, const uint8_t* payload, size_t length) {
    if (!ready || !client->isConnected()) {
        Serial.println("TX indisponível: BLE desligado");
        return false;
    }
    uint8_t frame[nano::MaxCommand];
    const size_t size = nano::encodeFrame(type, payload, length, frame);
    if (!size) return false;
    Serial.printf("[%lu ms] TX C304 %lu:", millis(), static_cast<unsigned long>(type));
    printBytes(frame, size, size);
    ++writes;
    const bool success = writer->writeValue(frame, size, true);
    Serial.println(success ? "TX aceite pelo GATT" : "TX falhou no GATT");
    return success;
}

void requestState() {
    // StateRequest { action: READ }; includes preset names in the response.
    const uint8_t request[] = {0x08, 0x03};
    stateRequestedAt = millis();
    sendFrame(nano::StateRequest, request, sizeof(request));
}

void pollState() {
    if (!ready || !stateDue || int32_t(millis() - stateDue) < 0) return;
    if (stateAttempts >= 2) {
        stateDue = 0;
        Serial.printf("RX 2 sem estado completo (notificações=%u)\n", notifications.load());
        return;
    }
    ++stateAttempts;
    requestState();
    stateDue = millis() + 8000;
}

void applyPreset(const nano::Event& event) {
    if (presetIndex != event.presetIndex) presetName[0] = 0;
    presetIndex = event.presetIndex;
    if (event.presetName[0]) strlcpy(presetName, event.presetName, sizeof(presetName));
}

void logMeter(const nano::Event& event) {
    Serial.printf("[%lu ms] RX 128 #%u nota=%s cents=%+.2f centrado=%d campo6=%d descodificado=%d |",
                  static_cast<unsigned long>(event.receivedAt), count128,
                  event.note[0] ? event.note : "-", event.cents, event.centered,
                  event.deviationValid, event.valid);
    printBytes(event.sample, std::min(event.bodyLength, sizeof(event.sample)), event.bodyLength);
}

void apply(const nano::Event& event) {
    if (event.type == nano::TunerMetering) {
        ++count128;
        last128 = event.receivedAt;
        reading = event;
        reading.valid = event.valid && event.note[0];
        if (reading.valid) ++valid128;
        if (!modeKnown && reading.valid) tunerMode = true;
        if (waitingAfterPreset) {
            waitingAfterPreset = false;
            Serial.printf("PRESET RX 128 após %lu ms",
                          static_cast<unsigned long>(event.receivedAt - presetAt));
            if (hadMeterBeforePreset) {
                Serial.printf("; intervalo entre 128=%lu ms",
                              static_cast<unsigned long>(event.receivedAt - lastBeforePreset));
            }
            Serial.println();
            logMeter(event);
        } else if (traceAll || count128 <= 8 || count128 % 50 == 0 || !event.valid) {
            logMeter(event);
        }
        return;
    }
    if (event.type == nano::TunerMode) {
        ++count127;
        Serial.printf("[%lu ms] RX 127 #%u tunerMode=%d liveTuner=%d muted=%d ref=%.2f descodificado=%d |",
                      static_cast<unsigned long>(event.receivedAt), count127, event.mode,
                      event.live, event.muted, event.hz, event.valid);
        printBytes(event.sample, std::min(event.bodyLength, sizeof(event.sample)), event.bodyLength);
        reading.valid = false;
    }
    if (!event.valid) {
        if (event.type == nano::StateResponse) {
            Serial.printf("RX 2 inválido (%u bytes)\n", static_cast<unsigned>(event.bodyLength));
        }
        return;
    }
    if (std::isfinite(event.hz) && event.hz >= 400 && event.hz <= 480) referenceHz = event.hz;
    if (event.muted >= 0) mute = event.muted;
    else if (event.type == nano::TunerMode && event.mode == 1) mute = 0;
    if (event.type == nano::TunerMode) {
        // The Nano may omit a false tunerMode in its notification.
        modeKnown = true;
        tunerMode = event.mode == 1;
    }
    if (event.type == nano::StateResponse) {
        stateDue = 0;
        if (!presetAt || int32_t(stateRequestedAt - presetAt) > 0 ||
            presetIndex == event.presetIndex) {
            applyPreset(event);
        } else if (!presetName[0] && stateAttempts < 2) {
            stateDue = millis() + 200;
        }
        Serial.printf("RX 2 preset=%02u nome=\"%s\" ref=%.2f muted=%d bytes=%u\n",
                      event.presetIndex + 1, event.presetName, event.hz, event.muted,
                      static_cast<unsigned>(event.bodyLength));
    }
    if (event.type == nano::PresetChange) {
        ++count29;
        waitingAfterPreset = tunerMode;
        modeKnown = true;
        tunerMode = false;
        applyPreset(event);
        reading.valid = false;
        presetAt = event.receivedAt;
        lastBeforePreset = last128;
        hadMeterBeforePreset = last128 != 0;
        Serial.printf("[%lu ms] RX 29 preset físico %02u nome=\"%s\" RX128 antes=%u\n",
                      static_cast<unsigned long>(presetAt), event.presetIndex + 1, presetName, count128);
        draw();
        const uint8_t ack[] = {0x20, 0x01};
        sendFrame(nano::PresetAck, ack, sizeof(ack));
    }
}

void pollEvents() {
    if (!ready) return;
    if (dropped.exchange(0) != 0) {
        xQueueReset(incoming);
        reading.valid = false;
        mute = -1;
        referenceHz = 0;
        Serial.println("RX fila cheia; dados intermédios descartados");
    }
    nano::Event event;
    while (client->isConnected() && xQueueReceive(incoming, &event, 0) == pdTRUE) apply(event);
}

void help() {
    Serial.println("Comandos: status | lcd | lcdid | trace on/off | state");
    Serial.println("  tunerMode 0/1 | liveTuner 0/1 | muted 0/1  (envia só esse campo)");
    Serial.println("  tuner <mode 0/1> <live 0/1> <mute 0/1>  (mensagem completa se mode=1)");
    Serial.println("127: -1 indica campo omitido. As escritas de teste podem alterar o modo ou silenciar a saída.");
}

void status() {
    const uint32_t now = millis();
    const long age = last128 ? static_cast<long>(now - last128) : -1;
    Serial.printf("[%lu ms] STATUS BLE=%s ligações=%u scans=%u RX127=%u RX128=%u válidas=%u RX29=%u TX=%u idade128=%ld ms actual=%d ref=%.2f MUTE=%d heap=%u min=%u\n",
                  millis(), linkText, connections, scans, count127, count128, valid128, count29,
                  writes, age, readingFresh(now), referenceHz, mute,
                  ESP.getFreeHeap(), ESP.getMinFreeHeap());
    Serial.printf("UI=%s preset=%d nome=\"%s\" notificações=%u\n",
                  !ready ? "BLE" : tunerMode ? "AFINADOR" : "PERFORMANCE",
                  presetIndex + 1, presetName, notifications.load());
    if (waitingAfterPreset) {
        Serial.printf("PRESET sem novo RX 128 há %lu ms\n", static_cast<unsigned long>(now - presetAt));
    }
}

bool isBit(const char* token) {
    return token && (token[0] == '0' || token[0] == '1') && token[1] == 0;
}

void command(char* line) {
    char* rest;
    const char* name = strtok_r(line, " \t", &rest);
    if (!name) return;
    const char* a = strtok_r(nullptr, " \t", &rest);
    const char* b = strtok_r(nullptr, " \t", &rest);
    const char* c = strtok_r(nullptr, " \t", &rest);
    const char* extra = strtok_r(nullptr, " \t", &rest);
    if (!a) {
        if (!strcmp(name, "help")) return help();
        if (!strcmp(name, "status")) return status();
        if (!strcmp(name, "lcd")) return screen::test();
        if (!strcmp(name, "lcdid")) return screen::identify();
        if (!strcmp(name, "state")) {
            requestState();
            return;
        }
    }
    if (!strcmp(name, "trace") && a && !b && (!strcmp(a, "on") || !strcmp(a, "off"))) {
        traceAll = !strcmp(a, "on");
        Serial.printf("RX 128 trace=%s\n", a);
        return;
    }

    uint8_t payload[11];
    size_t size = 0;
    if (!strcmp(name, "tuner") && isBit(a) && isBit(b) && isBit(c) && !extra) {
        payload[size++] = 0x20;
        payload[size++] = a[0] - '0';
        if (a[0] == '1') {
            const float hz = referenceHz > 0 ? referenceHz : 440.0f;
            Serial.printf("DIAG ref enviada=%.1f Hz (%s)\n", hz, referenceHz > 0 ? "observada" : "valor por omissão");
            payload[size++] = 0x2d;
            memcpy(payload + size, &hz, sizeof(hz));
            size += sizeof(hz);
            payload[size++] = 0x30;
            payload[size++] = b[0] - '0';
            payload[size++] = 0x38;
            payload[size++] = c[0] - '0';
        } else if (b[0] != '0' || c[0] != '0') {
            Serial.println("Para desligar: tuner 0 0 0");
            return;
        }
    } else if (isBit(a) && !b) {
        if (!strcmp(name, "tunerMode")) payload[size++] = 0x20;
        if (!strcmp(name, "liveTuner")) payload[size++] = 0x30;
        if (!strcmp(name, "muted")) payload[size++] = 0x38;
        if (size) payload[size++] = a[0] - '0';
    }
    if (!size) {
        Serial.println("Comando inválido. Escreva help.");
        return;
    }
    reading.valid = false;
    draw();
    sendFrame(nano::TunerMode, payload, size);
}

void pollSerial() {
    static char line[80];
    static size_t length = 0;
    static bool overflow = false;
    while (Serial.available()) {
        const int ch = Serial.read();
        if (ch == '\r' || ch == '\n') {
            if (overflow) Serial.println("Comando demasiado longo");
            else if (length) {
                line[length] = 0;
                command(line);
            }
            length = 0;
            overflow = false;
        } else if (length < sizeof(line) - 1) {
            if (ch >= 32 || ch == '\t') line[length++] = ch;
        } else {
            overflow = true;
        }
    }
}

}

void setup() {
    Serial.begin(115200);
    Serial.printf("\nNEOCORTEX Fase 01 | ESP32 rev %u | %u MHz | flash %u B\n",
                  ESP.getChipRevision(), ESP.getCpuFreqMHz(), ESP.getFlashChipSize());
    screen::begin();
    candidates = xQueueCreate(1, sizeof(ble_addr_t));
    incoming = xQueueCreate(32, sizeof(nano::Event));
    if (!candidates || !incoming || !NimBLEDevice::init("NeoCortex")) {
        Serial.println("BLE falhou ao iniciar");
        linkText = "BLE | ERRO";
        while (true) {
            draw();
            delay(100);
        }
    }
    if (!NimBLEDevice::setCustomGapHandler(onGapEvent)) {
        Serial.println("BLE falhou ao registar notificações");
        linkText = "BLE | ERRO";
        while (true) {
            draw();
            delay(100);
        }
    }
    NimBLEDevice::setMTU(247);
    NimBLEDevice::setSecurityAuth(true, false, true);
    client = NimBLEDevice::createClient();
    if (!client) {
        Serial.println("BLE falhou ao criar cliente");
        linkText = "BLE | ERRO";
        while (true) {
            draw();
            delay(100);
        }
    }
    client->setClientCallbacks(&clientCallbacks, false);
    client->setConnectTimeout(5000);
    client->setConnectionParams(12, 12, 0, 400);
    scan = NimBLEDevice::getScan();
    scan->setScanCallbacks(&scanCallbacks);
    scan->setActiveScan(true);
    scan->setInterval(100);
    scan->setWindow(60);
    scan->setMaxResults(0);
    help();
}

void loop() {
    pollLink();
    pollEvents();
    draw();
    pollState();
    pollSerial();
    delay(10);
}
