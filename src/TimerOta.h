#pragma once
#include <WebServer.h>

#define TIMER_VERSION "1.0.0"
bool timerOtaConfirmButton();
bool timerOtaWaiting();
void timerOtaInstallRoutes(WebServer& server);
