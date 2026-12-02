#include "Commands.h"
#include "LiveResource.h"
#include "NanoProtocol.h"
#include "TunerDisplay.h"

#include <cassert>
#include <cmath>
#include <cstring>

int main() {
    // All four assignment fields are sent while the loaded preset stays fixed.
    const int8_t slots[4] = {5, 28, 12, 4};
    const uint8_t expected[] = {0x18,0,0x20,12,0x28,5,0x30,28,0x38,12,0x40,4,0x48,2};
    uint8_t encoded[16];
    assert(command::assignments(12,slots,2,encoded) == sizeof(expected));
    assert(!std::memcmp(encoded,expected,sizeof(expected)));
    assert(command::assignments(12,slots,0,encoded) == sizeof(expected) && encoded[13] == 4);
    const int8_t invalid[4] = {5, -1, 12, 4};
    assert(command::assignments(12,invalid,2,encoded) == 0);

    const uint8_t ir[] = {0x18,3,0x20,4};
    nano::Event change;
    assert(nano::parse(nano::Selector,ir,sizeof(ir),change));
    assert(change.selector == 3 && change.selectorValue == 4);
    char current[64] = "Saved IR";
    nano::resolveResourceName(current,sizeof(current),"Selected IR","Previous",true,true);
    assert(!std::strcmp(current,"Selected IR"));
    std::strcpy(current,"Saved IR");
    nano::resolveResourceName(current,sizeof(current),"","Previous",true,true);
    assert(!*current);

    const uint8_t mode[] = {0x20,1,0x2d,0,0,0xdc,0x43,0x38,1};
    nano::Event tunerMode;
    assert(nano::parse(nano::TunerMode,mode,sizeof(mode),tunerMode));
    assert(tunerMode.mode == 1 && tunerMode.hz == 440 && tunerMode.muted == 1);
    const uint8_t input[] = {0x22,2,'F','#',0x2d,0,0,0x80,0xc1,0x30,0,0x38,0};
    nano::Event meter;
    assert(nano::parse(nano::TunerMetering,input,sizeof(input),meter));
    assert(meter.centsKnown && meter.cents == -16 && meter.centeredKnown && !meter.centered);
    assert(meter.deviationValid == 0 && tuner::usable(meter.note,meter.cents)); // NanOS may report a false validity flag.
    assert(!tuner::usable("H",8) && !tuner::usable("",0) && !tuner::usable("F#3",5));
    assert(tuner::usable("G\xe2\x99\xaf",0));
    const uint8_t zero[] = {0x22,1,'A',0x38,1}; // Proto3 can omit a zero deviation.
    nano::Event centered;
    assert(nano::parse(nano::TunerMetering,zero,sizeof(zero),centered));
    assert(!centered.centsKnown && centered.cents == 0 && centered.centered && tuner::usable(centered.note,centered.cents));

    tuner::Display view;
    view.tick(10,"A",-16,true,false,3,5);
    assert(view.needle == -16);
    view.tick(43,"A",-14,true,false,3,5);
    assert(view.needle > -16 && view.needle < -14);
    view.tick(76,"B",20,true,false,3,5);
    assert(view.needle == 20);
    const float prior = view.phase;
    view.tick(109,"B",0,true,true,3,5);
    assert(view.phase == prior);
    view.tick(142,"",0,false,false,3,5);
    assert(view.phase == prior && view.needle == 0 && !*view.note);
}
