#include "Transport.h"

#include <NimBLEDevice.h>
#include <atomic>
#include <cctype>

namespace transport {
namespace {

constexpr uint32_t ScanMs = 5000;
constexpr uint32_t RetryMs = 1500;

struct Write {
    uint32_t type;
    unsigned generation;
    unsigned presetEpoch;
    uint16_t token;
    Access access;
    uint8_t size;
    uint8_t frame[nano::MaxCommand];
};

QueueHandle_t candidates, incoming, catalogue, outgoing, results;
NimBLEClient* client;
NimBLERemoteCharacteristic* writer;
NimBLEScan* scan;
nano::Receiver receiver;
std::atomic<int> disconnectReason{0};
std::atomic<unsigned> dropped{0};
std::atomic<unsigned> notifications{0};
std::atomic<uint16_t> notifyHandle{0};
std::atomic<const char*> linkText{"BLE | A INICIAR"};
std::atomic<bool> ready{false};
std::atomic<bool> locked{true};
std::atomic<bool> reconnectRequested{false};
std::atomic<unsigned> connections{0};
std::atomic<unsigned> presetEpoch{1};
std::atomic<unsigned> userEpoch{0};
uint32_t retryAt;
unsigned scans;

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
    if (receiver.ingest(data, length, millis(), event)) {
        event.presetEpoch = event.valid && event.type == nano::PresetChange ?
            presetEpoch.fetch_add(1) + 1 : presetEpoch.load();
        if (event.valid && event.hasNames) xQueueOverwrite(catalogue, &receiver.catalogue());
        if (xQueueSend(incoming, &event, 0) != pdTRUE) ++dropped;
    }
    return 0;
}

void prepareRetry() {
    ready.store(false);
    notifyHandle.store(0);
    ++presetEpoch;
    writer = nullptr;
    xQueueReset(incoming);
    xQueueReset(catalogue);
    xQueueReset(candidates);
    xQueueReset(outgoing);
    notifications.store(0);
    retryAt = millis() + RetryMs;
    linkText.store("BLE | A AGUARDAR");
}

void connectNano(const NimBLEAddress& address) {
    scan->stop();
    linkText.store("BLE | A LIGAR");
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
            linkText.store("BLE | LIGADO");
            ++connections;
            ready.store(true);
            Serial.printf("[%lu ms] BLE ligação #%u: %04X/C305 notificações activas. Escuta inicial.\n",
                          millis(), connections.load(), serviceId);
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
        linkText.store("BLE | A PROCURAR");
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

void worker(void*) {
    for (;;) {
        if (reconnectRequested.exchange(false)) {
            if (client->isConnected()) client->disconnect();
            prepareRetry();
        }
        pollLink();
        Write job;
        if (xQueueReceive(outgoing, &job, 0) == pdTRUE) {
            const bool allowed = ready.load() && client->isConnected() &&
                job.generation == connections.load() &&
                (job.access != Access::User || (!locked.load() && job.presetEpoch == presetEpoch.load()));
            const bool ok = allowed && writer->writeValue(job.frame, job.size, true);
            Serial.printf("[%lu ms] TX %lu token=%u %s\n", millis(),
                          static_cast<unsigned long>(job.type), job.token, ok ? "GATT OK" : "recusado");
            if (job.token) {
                Result result{job.type, job.token, ok};
                xQueueSend(results, &result, 0);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

}

bool begin() {
    candidates = xQueueCreate(1, sizeof(ble_addr_t));
    incoming = xQueueCreate(24, sizeof(nano::Event));
    catalogue = xQueueCreate(1, sizeof(nano::PresetNames));
    outgoing = xQueueCreate(12, sizeof(Write));
    results = xQueueCreate(12, sizeof(Result));
    if (!candidates || !incoming || !catalogue || !outgoing || !results ||
        !NimBLEDevice::init("NeoCortex") || !NimBLEDevice::setCustomGapHandler(onGapEvent)) {
        linkText.store("BLE | ERRO");
        return false;
    }
    NimBLEDevice::setMTU(247);
    NimBLEDevice::setSecurityAuth(true, false, true);
    client = NimBLEDevice::createClient();
    if (!client) {
        linkText.store("BLE | ERRO");
        return false;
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
    if (xTaskCreatePinnedToCore(worker, "nano-ble", 6144, nullptr, 2, nullptr, 0) != pdPASS) {
        linkText.store("BLE | ERRO");
        return false;
    }
    return true;
}

bool send(uint32_t type, const uint8_t* payload, size_t size, Access access, uint16_t token) {
    if (!outgoing || !ready.load() || (access == Access::User && locked.load())) return false;
    Write job{};
    job.presetEpoch = userEpoch.load();
    if (access == Access::User && job.presetEpoch != presetEpoch.load()) return false;
    job.size = nano::encodeFrame(type, payload, size, job.frame);
    job.type = type;
    job.generation = connections.load();
    job.access = access;
    job.token = token;
    return job.size && xQueueSend(outgoing, &job, 0) == pdTRUE;
}

bool read(nano::Event& event) { return incoming && xQueueReceive(incoming, &event, 0) == pdTRUE; }
bool takeCatalogue(nano::PresetNames& names) { return catalogue && xQueueReceive(catalogue, &names, 0) == pdTRUE; }
bool result(Result& result) { return results && xQueueReceive(results, &result, 0) == pdTRUE; }
bool connected() { return ready.load(); }
unsigned generation() { return connections.load(); }
unsigned received() { return notifications.load(); }
unsigned overflow() { return dropped.exchange(0); }
const char* status() { return linkText.load(); }
void reconnect() { reconnectRequested.store(true); }
void setStageLock(bool enabled) { locked.store(enabled); }
void setUserContext(unsigned epoch) { userEpoch.store(epoch); }

}
