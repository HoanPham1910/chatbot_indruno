#pragma once

#include <Arduino.h>

extern TaskHandle_t displayTaskHandle;

void initDisplay();
void displaySetText(const char* line1, const char* line2, const char* line3);
void displaySetVideoPlaying(bool enable);
void TaskDisplayAvatar(void* pv);