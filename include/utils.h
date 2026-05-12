#pragma once

#include <Arduino.h>

String parseJsonString(const String& json, const char* key);
void writeWavHeader(uint8_t* buf, int dataSize);