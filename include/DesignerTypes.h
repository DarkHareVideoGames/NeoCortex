#pragma once

#include "Panel.h"

namespace panel { namespace ui {
enum class Action : uint8_t;
enum class Binding : uint8_t;
enum class Kind : uint8_t;
enum class Font : uint8_t;

constexpr uint32_t Unset = 0x10000;
constexpr uint8_t MaxLayers = 160;

struct Asset {
    uint16_t w, h;
    uint8_t bits;
    uint16_t key;
    bool colorKey;
    const uint8_t* pixels;
    const uint16_t* palette;
    const uint8_t* mask;
};

struct AssetVariant { const char* key; const Asset* asset; };

struct Element {
    Rect rect, touch;
    Kind kind;
    Font font;
    struct Style {
        uint32_t color, bg, border;
    } styles[4]; // normal, active, inactive, pressed
    Binding binding, condition, unless, tint, enabled;
    Action action;
    uint8_t index, arg, size, radius, align, valign;
    bool compact;
    const char* text;
    const Asset* asset;
    const AssetVariant* variants;
    uint8_t variantCount;
    Action longAction;
    uint8_t longArg;
    uint16_t pulseMs;
    uint8_t pulseMin, pulseMax;
    uint16_t yellowColor, purpleColor, successColor, errorColor;
    bool maskTint, dim, footswitch;
    uint8_t stroke, segments, gap, scale;
    bool triangles;
};

struct Layout {
    const Element* elements;
    uint8_t count;
};

struct Hit {
    Action action;
    uint8_t arg;
    Rect rect;
};

Hit hit(Page page, Point point);
Hit longHit(Page page, Point point);
Hit hit(Page page, Point point, Action only);
Point target(Page page, Hit hit);
} }
