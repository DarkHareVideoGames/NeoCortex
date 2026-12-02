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
            event.centsKnown = true;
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
            else { event.centered = value != 0; event.centeredKnown = true; }
            break;
        }
    }
    return true;
}

void nameFromRecord(const Field& record, char (&name)[PresetNameSize], uint32_t key = 1) {
    Reader reader{record.data, record.data + record.size};
    while (reader.cursor != reader.end) {
        Field field;
        if (!reader.next(field)) return;
        if (field.number != key || field.wire != 2) continue;
        size_t size = std::min(field.size, sizeof(name) - 1);
        memcpy(name, field.data, size);
        name[size] = 0;
        return;
    }
}

// Cabinet settings field 8 may occur inside a nested response.
bool cabinetParameters(const uint8_t* data, size_t size, float* values, unsigned depth = 0) {
    Reader reader{data, data + size};
    while (reader.cursor != reader.end) {
        Field field;
        if (!reader.next(field)) return false;
        if (field.number != 8 || field.wire != 2 || field.size < 5 ||
            field.size > 15 || field.size % 5) continue;
        Reader nested{field.data, field.data + field.size};
        float result[3] = {};
        bool valid = true;
        while (nested.cursor != nested.end) {
            Field entry;
            if (!nested.next(entry) || entry.wire != 5 || entry.number < 1 || entry.number > 3) {
                valid = false;
                break;
            }
            const float value = readFloat(entry);
            if (!std::isfinite(value) || value < 0 || value > 1) {
                valid = false;
                break;
            }
            result[entry.number - 1] = value;
        }
        if (valid) {
            memcpy(values, result, sizeof(result));
            return true;
        }
    }
    if (depth == 3) return false;
    reader.cursor = data;
    while (reader.cursor != reader.end) {
        Field field;
        if (!reader.next(field)) return false;
        if (field.wire == 2 && field.size && cabinetParameters(field.data, field.size, values, depth + 1)) return true;
    }
    return false;
}

void parseDetails(const Field& field, PresetDetails& details) {
    const uint32_t n = field.number;
    if (field.wire == 0) {
        const uint64_t value = field.value;
        if (n >= 3 && n <= 7 && value <= 255) details.controls[n - 3] = value;
        if (n == 9 && value <= 5) details.bank = value;
        if (n == 11 && value <= 5) details.capture = value;
        if (n == 12 && value <= 5) details.cabinet = value;
        if (n == 37) details.fourPresetMode = value != 0;
        if (n == 41) details.dirty = value != 0;
        if (n == 44 && value <= 255) details.controls[5] = value;
        if (n >= 48 && n <= 52 && value <= UINT32_MAX) details.models[n - 48] = value;
        constexpr unsigned fields[] = {14, 15, 38, 39};
        for (size_t i = 0; i < 4; ++i) {
            if (n == fields[i]) details.assignments[i] = value < PresetCount ? value : -1;
        }
    }
    if (field.wire == 2 && n == 31 && field.size >= FxCount) {
        details.bypassKnown = true;
        for (size_t i = 0; i < FxCount; ++i) {
            if (field.data[i] == 0) details.enabled |= 1U << i;
        }
    }
    if (field.wire == 2 && n == 32) nameFromRecord(field, details.captureName, 2);
    if (field.wire == 2 && n == 33) nameFromRecord(field, details.cabinetName, 2);
}

}

bool parse(uint32_t type, const uint8_t* payload, size_t length, Event& event,
           Catalogue* names) {
    Reader reader{payload, payload + length};
    bool hasNames = false;
    // The editor treats omitted proto3 false/zero values as defaults. Keep raw
    // presence in 127 for diagnostics and only infer unmuted if mode is on.
    if (type == StateResponse) {
        event.muted = 0;
        event.details.bank = 1;
        for (auto& index : event.details.assignments) index = 0;
    }
    if (type == CabResponse) {
        if (!cabinetParameters(payload, length, event.parameters)) return false;
        event.count = 3;
        return true;
    }
    if (type == Selector) event.selector = 0;
    while (reader.cursor != reader.end) {
        Field field;
        if (!reader.next(field)) return false;
        if (type == Selector && field.wire == 0) {
            if (field.number == 3) event.selector = field.value <= 4 ? field.value : -1;
            if (field.number == 4) event.selectorValue = field.value <= 24 ? field.value : 255;
        }
        if (type == TunerMode && !parseMode(field, event)) return false;
        if (type == TunerMetering && !parseMeter(field, event)) return false;
        if (type == StateResponse) {
            parseDetails(field, event.details);
            if (field.number == 13) {
                if (field.wire != 0 || field.value >= PresetCount) return false;
                event.presetIndex = field.value;
            }
            if (field.number == 18 && field.wire == 2) hasNames = true;
            if ((field.number == 17 || field.number == 19) && field.wire == 2) event.hasSlotNames = true;
            if (field.number == 46 && field.wire == 5) event.hz = readFloat(field);
            if (field.number == 63 && field.wire == 0) event.muted = field.value != 0;
        }
        if (type == PresetChange && field.number == 4) {
            if (field.wire != 0 || field.value >= PresetCount) return false;
            event.presetIndex = field.value;
        }
        if (type == PresetChange && field.wire == 0 && field.number >= 5 && field.number <= 8) {
            event.details.assignments[field.number - 5] = field.value < PresetCount ? field.value : -1;
        }
        if (type == PresetChange && field.number == 9 && field.wire == 0) {
            event.footswitchKnown = true;
            event.footswitch = field.value < 4 ? int8_t(field.value) : -1;
        }
        if ((type == PresetAck || type == RenameResponse) && field.number == 4 && field.wire == 0) {
            event.ok = field.value == 1;
        }
        if (type == DirtyChanged && field.number == 3 && field.wire == 0) event.details.dirty = field.value != 0;
        if (type == FxResponse && field.number == 4 && field.wire == 2) {
            if (field.size % 4) return false;
            event.count = std::min(field.size / 4, MaxParameters);
            memcpy(event.parameters, field.data, event.count * sizeof(float));
            for (size_t i = 0; i < event.count; ++i) {
                if (!std::isfinite(event.parameters[i]) || event.parameters[i] < 0 || event.parameters[i] > 1) return false;
            }
        }
        if (type == FxResponse && field.number == 3 && field.wire == 0 && field.value < FxCount) event.slot = field.value;
    }
    if (type == StateResponse && length == 0) return false;
    event.hasNames = hasNames;
    if (names && (hasNames || event.hasSlotNames)) {
        // Commit the catalogue only after the whole protobuf message was validated.
        if (hasNames) memset(names->presets, 0, sizeof(names->presets));
        size_t preset = 0, capture = 0, cabinet = 0;
        reader.cursor = payload;
        while (reader.cursor != reader.end) {
            Field field;
            if (!reader.next(field)) break;
            if (field.wire != 2) continue;
            if (field.number == 18 && preset < PresetCount) nameFromRecord(field, names->presets[preset++]);
            if (field.number == 17 && capture < CaptureCount) {
                auto& name = names->captures[capture++];
                name[0] = 0;
                nameFromRecord(field, name, 2);
            }
            if (field.number == 19 && cabinet < CabinetCount) {
                auto& name = names->cabinets[cabinet++];
                name[0] = 0;
                nameFromRecord(field, name);
            }
        }
        if (capture) for (; capture < CaptureCount; ++capture) names->captures[capture][0] = 0;
        if (cabinet) for (; cabinet < CabinetCount; ++cabinet) names->cabinets[cabinet][0] = 0;
    }
    if (names && (type == StateResponse || type == PresetChange)) {
        memcpy(event.presetName, names->presets[event.presetIndex], PresetNameSize);
    }
    return true;
}

void Receiver::reset() {
    active_ = false;
    used_ = 0;
    memset(&names_, 0, sizeof(names_));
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
    switch (type) {
        case StateResponse: case PresetChange: case PresetAck: case TunerMode:
        case TunerMetering: case FxResponse: case CabResponse: case RenameResponse:
        case Value: case Selector: case Bypass: case FxValue: case FxType:
        case CabSetting: case DirtyChanged: break;
        default: return false;
    }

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
