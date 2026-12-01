#include "DeviceIdentity.h"

#include <cassert>
#include <cstring>

int main() {
    using namespace device;
    Address publicAddress;
    publicAddress.type = 0;
    publicAddress.bytes[0] = 0x4e;
    publicAddress.bytes[5] = 0xf0;
    assert(kind(publicAddress) == AddressKind::Public);

    Address random = publicAddress;
    random.type = 1;
    assert(kind(random) == AddressKind::Static);
    assert(!sameStable(publicAddress, random));

    auto resolved = publicAddress;
    resolved.type = 2;
    assert(sameStable(publicAddress, resolved));
    resolved = random;
    resolved.type = 3;
    assert(sameStable(random, resolved));

    auto rpa = random;
    rpa.bytes[5] = 0x70;
    assert(kind(rpa) == AddressKind::Resolvable && !stable(rpa));
    assert(sameAdvertised(rpa, rpa) && !sameStable(rpa, rpa));
    rpa.bytes[5] = 0x30;
    assert(kind(rpa) == AddressKind::Private);
    rpa.bytes[5] = 0x80;
    assert(kind(rpa) == AddressKind::Invalid);

    Record stored;
    assert(wellFormed(stored));
    stored.identity = publicAddress;
    assert(wellFormed(stored) && verify(stored, publicAddress, false, ""));
    auto otherPublic = publicAddress;
    otherPublic.bytes[0] ^= 0x10;
    assert(!verify(stored, otherPublic, false, ""));
    assert(!verify(stored, random, true, ""));
    stored.bonded = 1;
    assert(!verify(stored, publicAddress, false, ""));
    strcpy(stored.serial, "DEVICE-123");
    assert(wellFormed(stored) && verify(stored, publicAddress, true, "DEVICE-123"));
    assert(!verify(stored, publicAddress, true, "") && !verify(stored, publicAddress, true, "DEVICE-456"));
    stored.identity = rpa;
    assert(!wellFormed(stored));
    const uint8_t absent[] = {' ', ' '};
    const uint8_t malformed[] = {'A', 0x00, 'B'};
    assert(!validSerial(absent, sizeof(absent)) && !validSerial(malformed, sizeof(malformed)));

    char text[18];
    format(publicAddress, text);
    assert(strcmp(text, "F0:00:00:00:00:4E") == 0);
}
