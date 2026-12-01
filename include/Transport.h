#pragma once

#include <Arduino.h>
#include "NanoProtocol.h"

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
void reconnect();
void setStageLock(bool locked);
void setUserContext(unsigned epoch);

}
