#pragma once

#include <cstddef>
#include <cstring>

namespace nano {

// Selectors identify live bank storage. Embedded names may describe the saved preset.
inline void resolveResourceName(char* name, size_t capacity, const char* catalogued,
                                const char* previous, bool changed, bool selected) {
    if (!selected || (changed && !*catalogued)) { name[0] = 0; return; }
    const char* value = *catalogued ? catalogued : *name ? nullptr : previous;
    if (!value) return;
    const auto length = std::strlen(value);
    const auto copied = length < capacity ? length : capacity - 1;
    std::memcpy(name, value, copied);
    name[copied] = 0;
}

}
