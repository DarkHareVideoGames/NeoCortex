#pragma once

#include <cstddef>
#include <cstdint>

namespace device {

struct Address {
    uint8_t bytes[6] = {};
    uint8_t type = 0xff;
};

enum class AddressKind : uint8_t { Public, Static, Resolvable, Private, Invalid };

constexpr size_t SerialSize = 49;
constexpr size_t AliasSize = 33;
constexpr size_t MaxDevices = 16;

struct Record {
    uint32_t version = 1;
    Address identity;
    uint8_t autoReconnect = 1;
    uint8_t released = 0;
    uint8_t bonded = 0;
    char serial[SerialSize] = {};
    char alias[AliasSize] = {};
    char name[AliasSize] = {};
};

struct Candidate {
    Address address;
    int16_t rssi = 0;
    char name[AliasSize] = {};
};

struct View {
    Record saved;
    Candidate found[MaxDevices];
    size_t count = 0;
    bool scanning = false;
    bool connected = false;
    const char* message = "";
};

AddressKind kind(const Address& address);
bool stable(const Address& address);
bool sameStable(const Address& a, const Address& b);
bool sameAdvertised(const Address& a, const Address& b);
bool wellFormed(const Record& record);
bool validSerial(const uint8_t* data, size_t length);
bool verify(const Record& saved, const Address& peer, bool encryptedBond, const char* serial);
void format(const Address& address, char (&output)[18]);
const char* kindName(const Address& address);

}
