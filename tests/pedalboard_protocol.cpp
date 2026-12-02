#include "Commands.h"
#include "NanoProtocol.h"

#include <cassert>
#include <cstring>

int main() {
    // A compact StateResponse: preset 12, 4-preset mode, assignments that
    // deliberately bear no relationship to its displayed number.
    const uint8_t state[] = {
        0x68, 11, 0x70, 5, 0x78, 40,
        0xa8, 2, 1, 0xb0, 2, 11, 0xb8, 2, 50, 0xc8, 2, 1,
        0x5a, 0, // A protobuf field with an unexpected but skippable wire type.
        0xfa, 1, 5, 0, 1, 0, 1, 0,
        0x80, 3, 18, 0x88, 3, 0,
        0x8a, 1, 5, 0x12, 3, 'A', 'm', 'p',
        0x92, 1, 6, 0x0a, 4, 'N', 'i', 'g', 'h',
        0x9a, 1, 4, 0x0a, 2, 'I', 'R',
        0x82, 2, 5, 0x12, 3, 'A', 'm', 'p',
        0x8a, 2, 4, 0x12, 2, 'I', 'R',
    };
    nano::Catalogue catalogue{};
    nano::Event result;
    assert(nano::parse(nano::StateResponse, state, sizeof(state), result, &catalogue));
    assert(result.presetIndex == 11 && result.details.dirty && result.details.fourPresetMode);
    assert(result.details.assignments[2] == 11 && result.details.assignments[3] == 50);
    assert(result.details.bypassKnown && result.details.enabled == 0x15);
    assert(result.details.models[0] == 18 && result.details.models[1] == 0);
    assert(!std::strcmp(result.details.captureName, "Amp") && !std::strcmp(result.details.cabinetName, "IR"));
    assert(result.hasNames && result.hasSlotNames);
    assert(!std::strcmp(catalogue.presets[0], "Nigh") && !std::strcmp(catalogue.captures[0], "Amp"));
    assert(!std::strcmp(catalogue.cabinets[0], "IR"));

    nano::Event incomplete;
    assert(!nano::parse(nano::StateResponse, state, sizeof(state) - 1, incomplete, &catalogue));
    assert(!std::strcmp(catalogue.cabinets[0], "IR"));

    const uint8_t change[] = {0x20, 11, 0x28, 5, 0x30, 40, 0x38, 11, 0x40, 11, 0x48, 3};
    nano::Event physical;
    assert(nano::parse(nano::PresetChange, change, sizeof(change), physical));
    assert(physical.presetIndex == 11 && physical.footswitch == 3 && physical.footswitchKnown && physical.details.assignments[2] == 11);
    const uint8_t otherSlot[] = {0x20, 11, 0x28, 5, 0x30, 40, 0x38, 11, 0x40, 11, 0x48, 4};
    nano::Event withoutActiveSlot;
    assert(nano::parse(nano::PresetChange, otherSlot, sizeof(otherSlot), withoutActiveSlot));
    assert(withoutActiveSlot.footswitch == -1 && withoutActiveSlot.footswitchKnown);
    const uint8_t omittedSlot[] = {0x20, 11, 0x28, 5, 0x30, 40, 0x38, 11, 0x40, 11};
    nano::Event slotOmittedByDevice;
    assert(nano::parse(nano::PresetChange, omittedSlot, sizeof(omittedSlot), slotOmittedByDevice));
    assert(slotOmittedByDevice.footswitch == -1 && !slotOmittedByDevice.footswitchKnown);

    uint8_t command[50];
    const uint8_t fx[] = {0x18, 3, 0x20, 0xfa, 0x2e}; // Delay model 6010.
    assert(command::effect(3, 6010, command) == sizeof(fx));
    assert(!std::memcmp(command, fx, sizeof(fx)));
    const size_t size = command::preset(11, result.details.assignments, command);
    assert(size == 50 && command[48] == 0x48 && command[49] == 2);
    assert(command::name(11, "Night", false, command) == 11 && command[4] == 0x2a);
    assert(command::name(11, "Night", true, command) == 11 && command[4] == 0x22);
    assert(command::name(64, "Night", false, command) == 0);
}
