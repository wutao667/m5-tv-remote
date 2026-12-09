#pragma once

#include "RemoteCodes.h"

namespace TimerApp {
using SendKey = bool (*)(RemoteKey);
void begin(SendKey send);
void startPowerBurst();
void update();
void draw();
void startSetup();
void printStatus();
}
