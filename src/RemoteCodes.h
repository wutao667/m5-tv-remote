#pragma once

#include <stdint.h>

enum RemoteKey : uint8_t { Power, Up, Down, Left, Right, Ok, Back, VolumeUp, VolumeDown, Menu, Home, KeyCount };

struct RemoteCode {
    const char* label;
    uint8_t frames;
    uint16_t spacesUs[11];
};

// IRext Offline Database profile 10913 (TV, mainland China). All commands share a
// 1000 us first mark, then 560 us marks, and a 12500 us final space per frame.
// https://manuals.plus/devices/irdb/remote/irext-mainland-xiaomi-tvs
constexpr RemoteCode remoteCodes[KeyCount] = {
    {"电源", 7, {600, 600, 1500, 1500, 600, 1500, 600, 1500, 600, 1500, 1500}},
    {"上", 8, {600, 1200, 600, 900, 1200, 600, 600, 900, 900, 1200, 1500}},
    {"下", 8, {600, 1200, 600, 900, 1200, 600, 600, 900, 1200, 1200, 600}},
    {"左", 8, {600, 1200, 600, 900, 1200, 600, 600, 1200, 1500, 900, 900}},
    {"右", 8, {600, 1200, 600, 900, 1200, 600, 600, 1200, 600, 600, 1200}},
    {"确认", 8, {600, 1200, 600, 900, 1200, 600, 600, 1500, 900, 600, 1500}},
    {"返回", 8, {600, 1200, 600, 900, 1200, 600, 600, 900, 1500, 1200, 900}},
    {"音量＋", 7, {600, 1200, 600, 900, 1200, 600, 600, 1500, 1200, 600, 600}},
    {"音量－", 8, {600, 1200, 600, 900, 1200, 600, 600, 1500, 1500, 600, 900}},
    {"菜单", 8, {600, 1200, 600, 900, 1200, 600, 600, 900, 600, 1200, 1200}},
    {"Home", 8, {600, 1200, 600, 900, 1200, 600, 600, 1200, 600, 900, 1200}},
};
