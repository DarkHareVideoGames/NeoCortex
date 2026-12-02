#include "Transport.h"

#include <NimBLEDevice.h>
#include <Preferences.h>
#include <mbedtls/aes.h>
#include <cstring>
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

struct Advertisement {
    device::Candidate candidate;
    bool likelyNano;
};
struct Action {
    DeviceAction kind;
    device::Address address;
    bool useSaved;
    char alias[device::AliasSize];
};

QueueHandle_t candidates, incoming, catalogue, outgoing, results, actions, views;
Preferences prefs;
bool storageReady;
device::View manager;
bool paused;
uint32_t manualScanUntil, connectUntil, viewAt, autoWaitSince;
bool reportedUnavailable;
device::Address requested;
std::atomic<bool> identityGate{false};
std::atomic<unsigned> revokeEpoch{0};
std::atomic<int> securityStatus{-1};
uint32_t observedAt[device::MaxDevices];
NimBLEClient* client;
uint16_t writer;
std::atomic<uint16_t> activeHandle{BLE_HS_CONN_HANDLE_NONE};
NimBLEScan* scan;
nano::Receiver receiver;
std::atomic<int> disconnectReason{0};
std::atomic<unsigned> dropped{0};
std::atomic<unsigned> notifications{0};
std::atomic<uint16_t> notifyHandle{0};
std::atomic<const char*> linkText{"BLE | A INICIAR"};
std::atomic<bool> ready{false};
std::atomic<bool> locked{true};
std::atomic<unsigned> connections{0};
std::atomic<unsigned> presetEpoch{1};
std::atomic<unsigned> userEpoch{0};
uint32_t retryAt;
device::Address addressOf(const NimBLEAddress& address) {
    device::Address result;
    result.type = address.getType();
    memcpy(result.bytes, address.getVal(), sizeof(result.bytes));
    return result;
}

NimBLEAddress asNimble(const device::Address& address, bool canonical = false) {
    ble_addr_t native{};
    native.type = canonical ? address.type & 1 : address.type;
    memcpy(native.val, address.bytes, sizeof(native.val));
    return NimBLEAddress(native);
}

bool hasSaved() { return device::stable(manager.saved.identity); }

void publish(const char* message = nullptr) {
    if (message) manager.message = message;
    manager.connected = ready.load();
    manager.scanning = scan->isScanning();
    xQueueOverwrite(views, &manager);
    viewAt = millis();
}

bool saveRecord(const device::Record& record) {
    if (!device::wellFormed(record) || !storageReady ||
        prefs.putBytes("association", &record, sizeof(record)) != sizeof(record)) {
        publish("Falha ao guardar em NVS");
        return false;
    }
    manager.saved = record;
    return true;
}

bool peerKeys(const device::Address& address, ble_store_value_sec& keys) {
    const auto id = asNimble(address, true);
    ble_store_key_sec query{};
    query.peer_addr = *id.getBase();
    return ble_store_read_peer_sec(&query, &keys) == 0;
}

bool matchesSaved(const device::Address& address) {
    if (!hasSaved()) return false;
    if (device::sameStable(manager.saved.identity, address)) return true;
    if (!manager.saved.bonded || device::kind(address) != device::AddressKind::Resolvable) return false;
    ble_store_value_sec keys{};
    if (!peerKeys(manager.saved.identity, keys) || !keys.irk_present) return false;

    // Bluetooth ah(IRK, prand). The store and HCI supply octets least significant first.
    uint8_t input[16] = {}, output[16] = {}, key[16];
    for (unsigned i = 0; i < 16; ++i) key[i] = keys.irk[15 - i];
    input[13] = address.bytes[5];
    input[14] = address.bytes[4];
    input[15] = address.bytes[3];
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    bool ok = mbedtls_aes_setkey_enc(&aes, key, 128) == 0 &&
              mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_ENCRYPT, input, output) == 0;
    mbedtls_aes_free(&aes);
    return ok && output[13] == address.bytes[2] && output[14] == address.bytes[1] &&
           output[15] == address.bytes[0];
}

class ScanCallbacks : public NimBLEScanCallbacks {
    void onResult(const NimBLEAdvertisedDevice* device) override {
        if (!device->isConnectable()) return;
        const auto name = device->getName();
        auto lower = name;
        for (auto& ch : lower) ch = std::tolower(static_cast<unsigned char>(ch));
        if (lower.find("nano cortex controller") != std::string::npos) return;
        Advertisement report{};
        report.likelyNano = lower.find("nano cortex") != std::string::npos;
        for (const auto service : nano::Services) {
            report.likelyNano |= device->isAdvertisingService(NimBLEUUID(service));
        }
        report.candidate.address = addressOf(device->getAddress());
        if (device::kind(report.candidate.address) == device::AddressKind::Invalid) return;
        report.candidate.rssi = device->getRSSI();
        strlcpy(report.candidate.name, name.c_str(), sizeof(report.candidate.name));
        xQueueSend(candidates, &report, 0);
    }
} scanCallbacks;

class ClientCallbacks : public NimBLEClientCallbacks {
    void onDisconnect(NimBLEClient*, int reason) override {
        identityGate.store(false);
        disconnectReason.store(reason == 0 ? -1 : reason);
    }
    void onConfirmPasskey(NimBLEConnInfo& peer, uint32_t) override {
        NimBLEDevice::injectConfirmPasskey(peer, false);
    }
} clientCallbacks;

int onGapEvent(ble_gap_event* gap, void*) {
    if (gap->type == BLE_GAP_EVENT_ENC_CHANGE) securityStatus.store(gap->enc_change.status);
    if (gap->type == BLE_GAP_EVENT_DISCONNECT) activeHandle.store(BLE_HS_CONN_HANDLE_NONE);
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
        if (event.valid && (event.hasNames || event.hasSlotNames)) xQueueOverwrite(catalogue, &receiver.catalogue());
        if (xQueueSend(incoming, &event, 0) != pdTRUE) ++dropped;
    }
    return 0;
}

void prepareRetry() {
    identityGate.store(false);
    ready.store(false);
    notifyHandle.store(0);
    ++presetEpoch;
    writer = 0;
    xQueueReset(incoming);
    xQueueReset(catalogue);
    xQueueReset(candidates);
    xQueueReset(outgoing);
    notifications.store(0);
    retryAt = millis() + RetryMs;
    linkText.store("BLE | A AGUARDAR");
}

void disconnectLink() {
    if (scan->isScanning()) scan->stop();
    if (client->isConnected()) client->disconnect();
    prepareRetry();
}

void rejected(const char* message) {
    Serial.printf("BLE %s\n", message);
    disconnectLink();
    publish(message);
}

bool securePeer(unsigned operation) {
    if (client->getConnInfo().isEncrypted()) return true;
    securityStatus.store(-1);
    if (ble_gap_security_initiate(client->getConnHandle()) != 0) return false;
    const auto deadline = millis() + 5000;
    while (securityStatus.load() < 0 && client->isConnected() &&
           int32_t(millis() - deadline) < 0 && operation == revokeEpoch.load()) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return securityStatus.load() == 0 && client->isConnected();
}

struct Range {
    uint16_t start = 0;
    uint16_t end = 0;
};

struct AttributeJob {
    Range services[3];
    uint16_t tx = 0, rx = 0, rxEnd = 0, serial = 0, cccd = 0;
    char serialValue[device::SerialSize] = {};
};

AttributeJob attribute;
SemaphoreHandle_t attributeMutex;
unsigned attributeSequence;
std::atomic<int> attributeStatus{0};

bool uuidIs(const ble_uuid_any_t& value, uint16_t expected) {
    return NimBLEUUID(value) == NimBLEUUID(expected);
}

// The callback context is a sequence number. A late NimBLE completion cannot
// access a retired stack frame or update the next operation after a timeout.
class AttributeCallback {
public:
    explicit AttributeCallback(void* token) {
        xSemaphoreTake(attributeMutex, portMAX_DELAY);
        current = uintptr_t(token) == attributeSequence && attributeStatus.load() < 0;
    }
    ~AttributeCallback() { xSemaphoreGive(attributeMutex); }
    bool current;
};

int foundService(uint16_t, const ble_gatt_error* error, const ble_gatt_svc* service, void* token) {
    AttributeCallback callback(token);
    if (!callback.current) return 1;
    if (error->status) {
        attributeStatus.store(error->status);
        return 0;
    }
    const uint16_t ids[] = {nano::Services[0], nano::Services[1], 0x180a};
    for (unsigned i = 0; i < 3; ++i) {
        if (uuidIs(service->uuid, ids[i])) {
            attribute.services[i].start = service->start_handle;
            attribute.services[i].end = service->end_handle;
        }
    }
    return 0;
}

int foundCharacteristic(uint16_t, const ble_gatt_error* error, const ble_gatt_chr* ch, void* token) {
    AttributeCallback callback(token);
    if (!callback.current) return 1;
    if (error->status) {
        attributeStatus.store(error->status);
        return 0;
    }
    if (attribute.rx && ch->def_handle > attribute.rx && ch->def_handle <= attribute.rxEnd) {
        attribute.rxEnd = ch->def_handle - 1;
    }
    if (uuidIs(ch->uuid, nano::WriteCharacteristic) &&
        (ch->properties & BLE_GATT_CHR_PROP_WRITE)) attribute.tx = ch->val_handle;
    if (uuidIs(ch->uuid, nano::NotifyCharacteristic) &&
        (ch->properties & BLE_GATT_CHR_PROP_NOTIFY)) attribute.rx = ch->val_handle;
    if (uuidIs(ch->uuid, 0x2a25) && (ch->properties & BLE_GATT_CHR_PROP_READ)) attribute.serial = ch->val_handle;
    return 0;
}

int foundDescriptor(uint16_t, const ble_gatt_error* error, uint16_t, const ble_gatt_dsc* desc, void* token) {
    AttributeCallback callback(token);
    if (!callback.current) return 1;
    if (error->status) attributeStatus.store(error->status);
    else if (uuidIs(desc->uuid, 0x2902)) attribute.cccd = desc->handle;
    return 0;
}

int attributeComplete(uint16_t, const ble_gatt_error* error, ble_gatt_attr*, void* token) {
    AttributeCallback callback(token);
    if (!callback.current) return 1;
    attributeStatus.store(error->status);
    return 0;
}

int serialRead(uint16_t, const ble_gatt_error* error, ble_gatt_attr* attr, void* token) {
    AttributeCallback callback(token);
    if (!callback.current) return 1;
    if (!error->status && attr && attr->om) {
        auto* bytes = reinterpret_cast<uint8_t*>(attribute.serialValue);
        const size_t n = OS_MBUF_PKTLEN(attr->om);
        if (n >= sizeof(attribute.serialValue) || os_mbuf_copydata(attr->om, 0, n, bytes) ||
            !device::validSerial(bytes, n)) attribute.serialValue[0] = 0;
        else attribute.serialValue[n] = 0;
    }
    attributeStatus.store(error->status);
    return 0;
}

void* attributeToken() {
    xSemaphoreTake(attributeMutex, portMAX_DELAY);
    const auto token = ++attributeSequence;
    attributeStatus.store(-1);
    xSemaphoreGive(attributeMutex);
    return reinterpret_cast<void*>(uintptr_t(token));
}

int waitAttribute(int rc, unsigned operation) {
    if (!rc) {
        const auto until = millis() + 4000;
        while (attributeStatus.load() < 0 && activeHandle.load() != BLE_HS_CONN_HANDLE_NONE &&
               operation == revokeEpoch.load() && int32_t(millis() - until) < 0) {
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }
    xSemaphoreTake(attributeMutex, portMAX_DELAY);
    const int result = rc ? rc : attributeStatus.load();
    attributeStatus.store(0);
    xSemaphoreGive(attributeMutex);
    return result;
}

bool discover(uint16_t conn, unsigned operation, uint16_t& tx, uint16_t& rx, uint16_t& cccd,
              uint16_t& serial) {
    attribute = {};
    const int services = waitAttribute(ble_gattc_disc_all_svcs(conn, foundService, attributeToken()), operation);
    if (services != BLE_HS_EDONE) {
        Serial.printf("BLE descoberta de servicos rc=%d\n", services);
        return false;
    }
    for (unsigned i = 0; i < 2; ++i) {
        const auto service = attribute.services[i];
        if (!service.start) continue;
        attribute.tx = attribute.rx = 0;
        attribute.rxEnd = service.end;
        const int chars = waitAttribute(ble_gattc_disc_all_chrs(conn, service.start, service.end, foundCharacteristic,
                                                               attributeToken()), operation);
        if (chars != BLE_HS_EDONE) {
            Serial.printf("BLE descoberta de caracteristicas rc=%d\n", chars);
            continue;
        }
        if (attribute.tx && attribute.rx && attribute.rxEnd > attribute.rx) {
            const int descriptors = waitAttribute(ble_gattc_disc_all_dscs(conn, attribute.rx, attribute.rxEnd,
                                                 foundDescriptor, attributeToken()), operation);
            if (descriptors == BLE_HS_EDONE && attribute.cccd) {
                tx = attribute.tx;
                rx = attribute.rx;
                cccd = attribute.cccd;
                break;
            }
            Serial.printf("BLE descoberta de CCCD rc=%d handle=%u\n", descriptors, attribute.cccd);
        }
    }
    if (!tx || !rx || !cccd) return false;
    const auto information = attribute.services[2];
    if (information.start && waitAttribute(ble_gattc_disc_all_chrs(conn, information.start, information.end,
                                 foundCharacteristic, attributeToken()), operation) == BLE_HS_EDONE) {
        serial = attribute.serial;
    }
    return true;
}

int gattWrite(uint16_t conn, uint16_t handle, const uint8_t* bytes, size_t length, unsigned operation) {
    return waitAttribute(ble_gattc_write_flat(conn, handle, bytes, length, attributeComplete,
                                            attributeToken()), operation);
}

bool requiresSecurity(int status) {
    return status == BLE_HS_ATT_ERR(BLE_ATT_ERR_INSUFFICIENT_AUTHEN) ||
           status == BLE_HS_ATT_ERR(BLE_ATT_ERR_INSUFFICIENT_ENC);
}

void connectNano(const device::Candidate& selected, bool manual) {
    const unsigned operation = revokeEpoch.load();
    const auto address = selected.address;
    const bool enrolled = hasSaved();
    if (enrolled && !matchesSaved(address)) return;
    if (!enrolled && !manual) return;
    if (enrolled && manager.saved.bonded) {
        ble_store_value_sec savedKeys{};
        if (!peerKeys(manager.saved.identity, savedKeys) || !savedKeys.ltk_present) {
            paused = true;
            return rejected("Bond indisponivel; esquecer e associar");
        }
    }

    scan->stop();
    linkText.store("BLE | A LIGAR");
    publish("A validar identidade...");
    char advertised[18];
    device::format(address, advertised);
    Serial.printf("BLE ligar %s tipo=%u (%s) manual=%u\n",
                  advertised, address.type, device::kindName(address), manual);
    receiver.reset();
    xQueueReset(incoming);
    if (!client->connect(asNimble(address))) {
        Serial.printf("BLE erro de ligacao=%d\n", client->getLastError());
        return rejected("Ligacao falhou");
    }

    auto peer = addressOf(client->getConnInfo().getIdAddress());
    if (device::stable(address) && !device::sameStable(address, peer)) return rejected("Identidade BLE divergente");

    const uint16_t conn = client->getConnHandle();
    activeHandle.store(conn);
    uint16_t tx = 0, rx = 0, cccd = 0, serialHandle = 0;
    if (!discover(conn, operation, tx, rx, cccd, serialHandle)) {
        return rejected("Servico Nano Cortex indisponivel");
    }
    if (operation != revokeEpoch.load()) return rejected("Ligacao cancelada");
    const bool requiresEncryption = manager.saved.bonded || !device::stable(address);
    if ((requiresEncryption || manual) && !securePeer(operation) && requiresEncryption) {
        paused = enrolled && manager.saved.bonded;
        return rejected("Bond nao autenticado");
    }
    if (!client->isConnected()) return rejected("Ligacao interrompida");

    if (serialHandle) {
        const int rc = waitAttribute(ble_gattc_read(conn, serialHandle, serialRead, attributeToken()), operation);
        if (requiresSecurity(rc) && securePeer(operation)) {
            waitAttribute(ble_gattc_read(conn, serialHandle, serialRead, attributeToken()), operation);
        }
    }
    const char* serial = attribute.serialValue;
    if (operation != revokeEpoch.load()) return rejected("Ligacao cancelada");
    if (enrolled && manager.saved.serial[0] && strcmp(manager.saved.serial, serial) != 0) {
        paused = true;
        return rejected("Numero de serie divergente ou indisponivel");
    }
    notifyHandle.store(rx);
    const uint8_t subscribe[] = {1, 0};
    int subscribed = gattWrite(conn, cccd, subscribe, sizeof(subscribe), operation);
    if (requiresSecurity(subscribed) && securePeer(operation)) {
        subscribed = gattWrite(conn, cccd, subscribe, sizeof(subscribe), operation);
    }
    if (subscribed || !client->isConnected()) {
        return rejected("Subscricao falhou");
    }
    if (operation != revokeEpoch.load()) return rejected("Ligacao cancelada");

    const auto info = client->getConnInfo();
    peer = addressOf(info.getIdAddress());
    const bool secure = info.isEncrypted() && info.isBonded();
    ble_store_value_sec keys{};
    const bool bonded = secure && device::stable(peer) && peerKeys(peer, keys) && keys.ltk_present;
    if (!device::stable(peer) || (!device::stable(address) && !bonded) ||
        (device::stable(address) && !device::sameStable(address, peer)) ||
        (enrolled && !device::verify(manager.saved, peer, bonded, serial))) {
        paused = enrolled;
        return rejected("Identidade ou numero de serie divergente");
    }
    if (!enrolled || (manager.saved.bonded != bonded) || (!manager.saved.serial[0] && serial[0])) {
        device::Record updated = manager.saved;
        updated.identity = peer;
        updated.identity.type &= 1;
        updated.bonded = bonded;
        strlcpy(updated.serial, serial, sizeof(updated.serial));
        if (selected.name[0]) strlcpy(updated.name, selected.name, sizeof(updated.name));
        if (!saveRecord(updated)) return rejected("Associacao nao guardada");
    }

    writer = tx;
    linkText.store("BLE | LIGADO");
    ++connections;
    ready.store(true);
    identityGate.store(operation == revokeEpoch.load());
    publish(bonded ? "Identidade validada / BOND" : "Identidade validada");
    char verified[18];
    device::format(peer, verified);
    Serial.printf("BLE validado identidade=%s tipo=%s bond=%u serial=%s MTU=%u\n",
                  verified, device::kindName(peer), bonded, serial[0] ? serial : "indisponivel", client->getMTU());
}

void pollLink() {
    const int reason = disconnectReason.exchange(0);
    if (reason) {
        Serial.printf("BLE desligado (motivo %d)\n", reason);
        prepareRetry();
    }
    const auto now = millis();
    if (manualScanUntil && int32_t(now - manualScanUntil) >= 0) {
        manualScanUntil = 0;
        if (!manager.count) publish("Nenhum Nano Cortex encontrado");
        else publish("Seleciona um Nano Cortex");
    }
    if (connectUntil && int32_t(now - connectUntil) >= 0) {
        connectUntil = 0;
        paused = true;
        publish("Dispositivo indisponivel");
    }
    const bool autoConnect = hasSaved() && manager.saved.autoReconnect && !paused;
    const bool idle = !ready.load() && !client->isConnected();
    const bool wanted = !manager.saved.released &&
                        (manualScanUntil || (idle && (connectUntil || autoConnect)));
    if (idle && autoConnect && !manager.saved.released && !manualScanUntil && !connectUntil) {
        if (!autoWaitSince) autoWaitSince = now;
        if (!reportedUnavailable && now - autoWaitSince >= 12000) {
            reportedUnavailable = true;
            Serial.println("BLE associado indisponivel; nenhum outro sera ligado");
            publish("Associado indisponivel. A aguardar");
        }
    } else {
        autoWaitSince = 0;
        reportedUnavailable = false;
    }
    if (!wanted) {
        if (scan->isScanning()) scan->stop();
        linkText.store(ready.load() ? "BLE | LIGADO" : manager.saved.released ? "BLE | LIBERTO" :
                       hasSaved() ? "BLE | DESLIGADO" : "BLE | SEM ASSOCIACAO");
    } else if (!scan->isScanning() && int32_t(now - retryAt) >= 0) {
        if (idle) linkText.store(hasSaved() ? "BLE | A AGUARDAR" : "BLE | SCAN");
        if (!scan->start(ScanMs)) retryAt = now + RetryMs;
    }
    Advertisement report{};
    while (xQueueReceive(candidates, &report, 0) == pdTRUE) {
        const auto& candidate = report.candidate;
        const bool same = matchesSaved(candidate.address);
        if (!same && !report.likelyNano) continue;
        size_t index = 0;
        for (; index < manager.count; ++index) {
            if (device::sameAdvertised(manager.found[index].address, candidate.address)) break;
        }
        if (index < device::MaxDevices) {
            if (index == manager.count) {
                ++manager.count;
                char mac[18];
                device::format(candidate.address, mac);
                Serial.printf("BLE SCAN %u %s %s RSSI=%d tipo=%u (%s)\n", unsigned(index + 1),
                              candidate.name, mac, candidate.rssi, candidate.address.type,
                              device::kindName(candidate.address));
            }
            if (candidate.name[0] || !manager.found[index].name[0]) {
                manager.found[index] = candidate;
            } else {
                manager.found[index].rssi = candidate.rssi;
            }
            observedAt[index] = now;
        }
        if (!wanted || !idle || int32_t(now - retryAt) < 0) continue;
        if (connectUntil && (hasSaved() ? same : device::sameAdvertised(requested, candidate.address))) {
            connectUntil = manualScanUntil = 0;
            connectNano(candidate, true);
            return;
        }
        if (!manualScanUntil && !connectUntil && autoConnect && same) {
            connectNano(candidate, false);
            return;
        }
    }
    if (now - viewAt >= 250) publish();
}

void applyAction(const Action& action) {
    switch (action.kind) {
        case DeviceAction::Scan:
            if (manager.saved.released) return publish("Retomar BLE antes de procurar");
            manager.count = 0;
            memset(observedAt, 0, sizeof(observedAt));
            xQueueReset(candidates);
            if (scan->isScanning()) scan->stop();
            manualScanUntil = millis() + 6500;
            publish("A procurar Nano Cortex...");
            break;
        case DeviceAction::Connect: {
            if (manager.saved.released) return publish("Retomar BLE antes de ligar");
            if (ready.load()) return publish("Ja ligado ao associado");
            if (!action.useSaved && !device::stable(action.address) &&
                device::kind(action.address) != device::AddressKind::Resolvable) {
                return publish("Seleciona um dispositivo valido");
            }
            if (hasSaved() && !action.useSaved && !matchesSaved(action.address)) {
                return publish("Esquece o associado antes de mudar");
            }
            if (action.useSaved && !hasSaved()) return publish("Seleciona um Nano na lista");
            paused = false;
            for (size_t i = 0; i < manager.count; ++i) {
                const auto& candidate = manager.found[i];
                if (millis() - observedAt[i] > 20000) continue;
                if (hasSaved() ? matchesSaved(candidate.address) :
                    device::sameAdvertised(action.address, candidate.address)) {
                    connectUntil = manualScanUntil = 0;
                    connectNano(candidate, true);
                    return;
                }
            }
            requested = action.address;
            connectUntil = millis() + 12000;
            publish("A aguardar o dispositivo escolhido");
            break;
        }
        case DeviceAction::Disconnect:
            paused = true;
            connectUntil = manualScanUntil = 0;
            disconnectLink();
            publish("Desligado. CONNECT para voltar");
            break;
        case DeviceAction::Forget: {
            if (!hasSaved()) return publish("Sem dispositivo associado");
            const auto previous = asNimble(manager.saved.identity, true);
            device::Record cleared{};
            cleared.autoReconnect = manager.saved.autoReconnect;
            cleared.released = manager.saved.released;
            if (!saveRecord(cleared)) {
                paused = true;
                disconnectLink();
                return;
            }
            paused = true;
            connectUntil = manualScanUntil = 0;
            disconnectLink();
            if (NimBLEDevice::isBonded(previous) && !NimBLEDevice::deleteBond(previous)) {
                publish("Associacao removida. Bond local por limpar");
            } else {
                publish("Associacao removida");
            }
            break;
        }
        case DeviceAction::AutoReconnect: {
            auto updated = manager.saved;
            updated.autoReconnect = !updated.autoReconnect;
            if (!saveRecord(updated)) return;
            if (updated.autoReconnect && !updated.released) paused = false;
            publish(updated.autoReconnect ? "Auto reconnect ligado" : "Auto reconnect desligado");
            break;
        }
        case DeviceAction::Release: {
            auto updated = manager.saved;
            updated.released = !updated.released;
            if (!saveRecord(updated)) {
                paused = true;
                disconnectLink();
                return;
            }
            connectUntil = manualScanUntil = 0;
            paused = updated.released;
            if (updated.released) disconnectLink();
            publish(updated.released ? "BLE livre para Cortex Cloud" : "BLE retomado");
            break;
        }
        case DeviceAction::Alias: {
            if (!hasSaved()) return publish("Sem dispositivo associado");
            auto updated = manager.saved;
            strlcpy(updated.alias, action.alias, sizeof(updated.alias));
            if (saveRecord(updated)) publish("Nome local guardado");
            break;
        }
    }
}

void worker(void*) {
    for (;;) {
        Action action;
        while (xQueueReceive(actions, &action, 0) == pdTRUE) applyAction(action);
        pollLink();
        Write job;
        if (xQueueReceive(outgoing, &job, 0) == pdTRUE) {
            const bool allowed = ready.load() && client->isConnected() &&
                job.generation == connections.load() &&
                (job.access != Access::User || (identityGate.load() && !locked.load() && job.presetEpoch == presetEpoch.load()));
            const bool ok = allowed && gattWrite(activeHandle.load(), writer, job.frame, job.size, revokeEpoch.load()) == 0;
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
    candidates = xQueueCreate(32, sizeof(Advertisement));
    actions = xQueueCreate(8, sizeof(Action));
    views = xQueueCreate(1, sizeof(device::View));
    attributeMutex = xSemaphoreCreateMutex();
    storageReady = prefs.begin("neo-bluetooth", false);
    if (storageReady && prefs.isKey("association")) {
        device::Record stored;
        if (prefs.getBytesLength("association") == sizeof(stored) &&
            prefs.getBytes("association", &stored, sizeof(stored)) == sizeof(stored) &&
            device::wellFormed(stored)) manager.saved = stored;
    }
    incoming = xQueueCreate(24, sizeof(nano::Event));
    catalogue = xQueueCreate(1, sizeof(nano::Catalogue));
    outgoing = xQueueCreate(12, sizeof(Write));
    results = xQueueCreate(12, sizeof(Result));
    if (!candidates || !actions || !views || !attributeMutex || !incoming || !catalogue || !outgoing || !results ||
        !NimBLEDevice::init("NeoCortex") || !NimBLEDevice::setCustomGapHandler(onGapEvent)) {
        linkText.store("BLE | ERRO");
        return false;
    }
    NimBLEDevice::setMTU(247);
    NimBLEDevice::setSecurityAuth(true, false, true);
    NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
    NimBLEDevice::setSecurityInitKey(BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID);
    NimBLEDevice::setSecurityRespKey(BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID);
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
    publish(hasSaved() ? "Dispositivo associado" : "Procura e seleciona o teu Nano");
    if (xTaskCreatePinnedToCore(worker, "nano-ble", 6144, nullptr, 2, nullptr, 0) != pdPASS) {
        linkText.store("BLE | ERRO");
        return false;
    }
    return true;
}

bool send(uint32_t type, const uint8_t* payload, size_t size, Access access, uint16_t token) {
    if (!outgoing || !ready.load() || (access == Access::User && (!identityGate.load() || locked.load()))) return false;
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
bool takeCatalogue(nano::Catalogue& names) { return catalogue && xQueueReceive(catalogue, &names, 0) == pdTRUE; }
bool result(Result& result) { return results && xQueueReceive(results, &result, 0) == pdTRUE; }
bool connected() { return ready.load(); }
unsigned generation() { return connections.load(); }
unsigned received() { return notifications.load(); }
unsigned overflow() { return dropped.exchange(0); }
const char* status() { return linkText.load(); }
bool manage(DeviceAction kind, const device::Address& address, const char* alias, bool useSaved) {
    Action action{kind, address, useSaved, {}};
    if (alias) strlcpy(action.alias, alias, sizeof(action.alias));
    if (kind == DeviceAction::Disconnect || kind == DeviceAction::Forget || kind == DeviceAction::Release) {
        ++revokeEpoch;
        identityGate.store(false);
    }
    return actions && xQueueSend(actions, &action, 0) == pdTRUE;
}

bool deviceView(device::View& view) {
    return views && xQueuePeek(views, &view, 0) == pdTRUE;
}
void setStageLock(bool enabled) { locked.store(enabled); }
void setUserContext(unsigned epoch) { userEpoch.store(epoch); }

}
