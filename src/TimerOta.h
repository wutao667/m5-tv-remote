#pragma once
#include <WebServer.h>

#define TIMER_VERSION "1.1.14"
void showUpdateProgress(int percent);
bool timerOtaActive();
void timerOtaInstallRoutes(WebServer& server);
