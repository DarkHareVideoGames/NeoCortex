#pragma once

#include <Arduino.h>
#include "NanoProtocol.h"
#include "DeviceIdentity.h"

namespace transport {

enum class Access : uint8_t { Read, Protocol, User };
struct Result {
    uint32_t type;
    uint16_t token;
    bool ok;
};

bool begin();
bool send(uint32_t type, const uint8_t* payload, size_t size, Access access, uint16_t token = 0);
bool read(nano::Event& event);
bool takeCatalogue(nano::PresetNames& names);
bool result(Result& result);
bool connected();
unsigned generation();
unsigned received();
unsigned overflow();
const char* status();
enum class DeviceAction : uint8_t { Scan, Connect, Disconnect, Forget, AutoReconnect, Release, Alias };
bool manage(DeviceAction action, const device::Address& address = {},
            const char* alias = nullptr, bool useSaved = false);
bool deviceView(device::View& view);
void setStageLock(bool locked);
void setUserContext(unsigned epoch);

}
