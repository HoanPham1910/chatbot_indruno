#ifndef OTA_UPDATE_H
#define OTA_UPDATE_H

#include <Arduino.h>

void startOTATask();
void sendHeartbeat(const char* host, int port);
#endif