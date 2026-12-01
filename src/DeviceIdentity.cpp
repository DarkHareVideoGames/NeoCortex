#include "DeviceIdentity.h"
#include <cstdio>
#include <cstring>

namespace device {

AddressKind kind(const Address& address) {
    constexpr uint8_t empty[6] = {};
    if (memcmp(address.bytes, empty, sizeof(empty)) == 0) return AddressKind::Invalid;
    if (address.type == 0 || address.type == 2) return AddressKind::Public;
    if (address.type != 1 && address.type != 3) return AddressKind::Invalid;
    switch (address.bytes[5] >> 6) {
        case 3: return AddressKind::Static;
        case 1: return address.type == 1 ? AddressKind::Resolvable : AddressKind::Invalid;
        case 0: return address.type == 1 ? AddressKind::Private : AddressKind::Invalid;
        default: return AddressKind::Invalid;
    }
}

bool stable(const Address& address) {
    const auto type = kind(address);
    return type == AddressKind::Public || type == AddressKind::Static;
}

bool sameStable(const Address& a, const Address& b) {
    return stable(a) && kind(a) == kind(b) && memcmp(a.bytes, b.bytes, 6) == 0;
}

bool sameAdvertised(const Address& a, const Address& b) {
    return sameStable(a, b) || (kind(a) != AddressKind::Invalid && a.type == b.type &&
                               memcmp(a.bytes, b.bytes, 6) == 0);
}

bool validSerial(const uint8_t* data, size_t length) {
    if (!length || length >= SerialSize) return false;
    bool content = false;
    for (size_t i = 0; i < length; ++i) {
        if (data[i] < 0x20 || data[i] > 0x7e) return false;
        content |= data[i] != ' ';
    }
    return content;
}

bool wellFormed(const Record& r) {
    if (r.version != 1 || r.autoReconnect > 1 || r.released > 1 || r.bonded > 1 ||
        !memchr(r.serial, 0, sizeof(r.serial)) || !memchr(r.alias, 0, sizeof(r.alias)) ||
        !memchr(r.name, 0, sizeof(r.name))) return false;
    if (r.identity.type == 0xff) return !r.bonded && !r.serial[0] && !r.alias[0] && !r.name[0];
    return stable(r.identity) && (!r.serial[0] ||
        validSerial(reinterpret_cast<const uint8_t*>(r.serial), strlen(r.serial)));
}

bool verify(const Record& saved, const Address& peer, bool encryptedBond, const char* serial) {
    return sameStable(saved.identity, peer) && (!saved.bonded || encryptedBond) &&
           (!saved.serial[0] || strcmp(saved.serial, serial) == 0);
}

void format(const Address& address, char (&output)[18]) {
    const auto* b = address.bytes;
    snprintf(output, sizeof(output), "%02X:%02X:%02X:%02X:%02X:%02X",
             b[5], b[4], b[3], b[2], b[1], b[0]);
}

const char* kindName(const Address& address) {
    switch (kind(address)) {
        case AddressKind::Public: return "publico";
        case AddressKind::Static: return "estatico aleatorio";
        case AddressKind::Resolvable: return "privado resoluvel";
        case AddressKind::Private: return "privado nao resoluvel";
        default: return "indeterminado";
    }
}

}
