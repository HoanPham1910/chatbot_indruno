#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

extern TaskHandle_t hWWFeed;
extern TaskHandle_t hWWFetch;

void startWakeWordTask();
