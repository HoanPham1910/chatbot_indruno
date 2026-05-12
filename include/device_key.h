#pragma once
#include <Arduino.h>

extern String deviceKey;

bool loadDeviceKeyFromFlash();
bool saveDeviceKeyToFlash(const String& key);
bool clearDeviceKeyFromFlash();

bool fetchDeviceKey(const char* serverHost, uint16_t serverPort);
bool initDeviceKey(const char* serverHost, uint16_t serverPort);

bool releaseDeviceKeyOnServer(const char* serverHost, uint16_t serverPort);
bool clearDeviceKeyFull(const char* serverHost, uint16_t serverPort);