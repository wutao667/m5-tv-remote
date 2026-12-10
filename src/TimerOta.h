#pragma once
#include <WebServer.h>

#define TIMER_VERSION "1.1.6"
bool timerOtaConfirmButton();
bool timerOtaActive();
bool timerOtaWaiting();
void timerOtaInstallRoutes(WebServer& server);
