#pragma once

#include <Arduino.h>

extern volatile int wifiBars;
int getWifiBars(int rssi);
bool initWiFiConfig();
void clearWiFiConfig();
void startNetworkMonitorTask();
String getSavedSSID();