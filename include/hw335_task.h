#pragma once

#include <Arduino.h>

extern TaskHandle_t hRGB;

extern volatile bool rgb_recording;
extern volatile bool rgb_ota;
void TaskOTA(void* pv);
void TaskRGB(void* pv);