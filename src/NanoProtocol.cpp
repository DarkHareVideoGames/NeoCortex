// Adapted from Dominik Schmidt's nano-cortex-controller (nano_link.c,
// nano_state.c) and nano-cortex-editor (index.html), MIT. See LICENSES.
#include "NanoProtocol.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace nano {
namespace {

uint32_t read32(const uint8_t* data) {
    return uint32_t(data[0]) | (uint32_t(data[1]) << 8) |
           (uint32_t(data[2]) << 16) | (uint32_t(data[3]) << 24);
}

struct Field {
    uint32_t number = 0;
    uint8_t wire = 0;
    uint64_t value = 0;
    const uint8_t* data = nullptr;
    size_t size = 0;
};

struct Reader {
    const uint8_t* cursor;
    const uint8_t* end;

    bool varint(uint64_t& value) {
        value = 0;
        for (unsigned shift = 0; shift < 64 && cursor != end; shift += 7) {
            const uint8_t byte = *cursor++;
            if (shift == 63 && byte > 1) return false;
            value |= uint64_t(byte & 0x7f) << shift;
            if (!(byte & 0x80)) return true;
        }
        return false;
    }

    bool next(Field& field) {
        field = {};
        uint64_t tag;
        if (!varint(tag) || tag < 8 || tag > UINT32_MAX) return false;
        field.number = tag >> 3;
        field.wire = tag & 7;
        uint64_t size;
        switch (field.wire) {
            case 0: return varint(field.value);
            case 1: size = 8; break;
            case 2: if (!varint(size)) return false; break;
            case 5: size = 4; break;
            default: return false;
        }
        if (size > uint64_t(end - cursor)) return false;
        field.data = cursor;
        field.size = size;
        cursor += size;
        return true;
    }
};

float readFloat(const Field& f) {
    // ESP32 uses IEEE754 and little-endian byte order, as does the wire format.
    if (f.wire == 5) {
        float value;
        memcpy(&value, f.data, sizeof(value));
        return value;
    }
    if (f.wire == 1) {
        double value;
        memcpy(&value, f.data, sizeof(value));
        return value;
    }
    return NAN;
}

bool parseMode(const Field& f, Event& event) {
    switch (f.number) {
        case 4: if (f.wire != 0) return false; event.mode = f.value != 0; break;
        case 5: if (f.wire != 5) return false; event.hz = readFloat(f); break;
        case 6: if (f.wire != 0) return false; event.live = f.value != 0; break;
        case 7: if (f.wire != 0) return false; event.muted = f.value != 0; break;
    }
    return true;
}

bool parseMeter(const Field& f, Event& event) {
    switch (f.number) {
        case 4:
            if (f.wire != 2 || f.size >= sizeof(event.note) ||
                memchr(f.data, '\0', f.size)) return false;
            memcpy(event.note, f.data, f.size);
            event.note[f.size] = '\0';
            break;
        case 5:
            event.cents = readFloat(f);
            if (!std::isfinite(event.cents)) return false;
            break;
        case 6:
        case 7: {
            uint64_t value = f.value;
            // Controller accepts a nested varint for centered as well.
            if (f.wire == 2 && f.number == 7) {
                Reader packed{f.data, f.data + f.size};
                if (!packed.varint(value) || packed.cursor != packed.end) return false;
            } else if (f.wire != 0) {
                return false;
            }
            if (f.number == 6) event.deviationValid = value != 0;
            else event.centered = value != 0;
            break;
        }
    }
    return true;
}

void nameFromRecord(const Field& record, char (&name)[PresetNameSize]) {
    Reader reader{record.data, record.data + record.size};
    while (reader.cursor != reader.end) {
        Field field;
        if (!reader.next(field)) return;
        if (field.number != 1 || field.wire != 2) continue;
        size_t size = std::min(field.size, sizeof(name) - 1);
        memcpy(name, field.data, size);
        name[size] = 0;
        return;
    }
}

}

bool parse(uint32_t type, const uint8_t* payload, size_t length, Event& event,
           PresetNames* names) {
    Reader reader{payload, payload + length};
    bool hasNames = false;
    // The editor treats omitted proto3 false/zero values as defaults. Keep raw
    // presence in 127 for diagnostics and only infer unmuted if mode is on.
    if (type == StateResponse) event.muted = 0;
    while (reader.cursor != reader.end) {
        Field field;
        if (!reader.next(field)) return false;
        if (type == TunerMode && !parseMode(field, event)) return false;
        if (type == TunerMetering && !parseMeter(field, event)) return false;
        if (type == StateResponse) {
            if (field.number == 13) {
                if (field.wire != 0 || field.value >= PresetCount) return false;
                event.presetIndex = field.value;
            }
            if (field.number == 18 && field.wire == 2) hasNames = true;
            if (field.number == 46 && field.wire == 5) event.hz = readFloat(field);
            if (field.number == 63 && field.wire == 0) event.muted = field.value != 0;
        }
        if (type == PresetChange && field.number == 4) {
            if (field.wire != 0 || field.value >= PresetCount) return false;
            event.presetIndex = field.value;
        }
    }
    if (type == StateResponse && length == 0) return false;
    if (names && hasNames) {
        // Keep the catalogue from the last complete response if parsing failed.
        memset(*names, 0, sizeof(*names));
        size_t index = 0;
        reader.cursor = payload;
        while (reader.cursor != reader.end && index < PresetCount) {
            Field field;
            if (!reader.next(field)) break;
            if (field.number == 18 && field.wire == 2) nameFromRecord(field, (*names)[index++]);
        }
    }
    if (names && (type == StateResponse || type == PresetChange)) {
        memcpy(event.presetName, (*names)[event.presetIndex], PresetNameSize);
    }
    return true;
}

void Receiver::reset() {
    active_ = false;
    used_ = 0;
    memset(names_, 0, sizeof(names_));
}

bool Receiver::ingest(const uint8_t* packet, size_t length, uint32_t now, Event& event) {
    if (length < 2) return false;
    const uint8_t flags = packet[1];
    const uint8_t* body = packet + 2;
    size_t size = length - 2;
    if (flags != 0xc0) {
        if (flags & 0x40) {
            used_ = 0;
            oversized_ = false;
            active_ = true;
        } else if (!active_ || now - updatedAt_ > 1500) {
            active_ = false;
            return false;
        }
        updatedAt_ = now;
        if (size > sizeof(buffer_) - used_) oversized_ = true;
        if (!oversized_) {
            memcpy(buffer_ + used_, body, size);
            used_ += size;
        }
        if (!(flags & 0x80)) return false;
        active_ = false;
        if (oversized_) return false;
        body = buffer_;
        size = used_;
    }
    if (size < 4) return false;
    const size_t payloadLength = size - 4;
    const uint32_t type = read32(body + payloadLength);
    if (type != TunerMode && type != TunerMetering &&
        type != PresetChange && type != StateResponse) return false;

    event = {};
    event.type = type;
    event.receivedAt = now;
    event.bodyLength = size;
    memcpy(event.sample, body, std::min(size, sizeof(event.sample)));
    event.valid = parse(type, body, payloadLength, event, &names_);
    return true;
}

size_t encodeFrame(uint32_t type, const uint8_t* payload, size_t length,
                   uint8_t (&output)[MaxCommand]) {
    if (length > sizeof(output) - 6) return 0;
    output[0] = length + 4;
    output[1] = 0xc0;
    memcpy(output + 2, payload, length);
    for (unsigned i = 0; i < 4; ++i) output[length + 2 + i] = type >> (i * 8);
    return length + 6;
}

}
