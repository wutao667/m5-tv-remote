#pragma once

#include "RemoteCodes.h"

namespace TimerApp {
using SendKey = bool (*)(RemoteKey);
void begin(SendKey send, bool network);
void startNetwork();
uint32_t sleepSeconds();
void startPowerBurst();
void update();
void draw();
void startSetup();
void printStatus();
}
