#ifndef DISPLAY_TASK_H
#define DISPLAY_TASK_H

#include <Arduino.h>

extern TaskHandle_t displayTaskHandle;

void initDisplay();
void startDisplayTask();
void TaskDisplayAvatar(void* pv);

void displaySetVideoPlaying(bool enable);

void displaySetText(
    const char* line1,
    const char* line2,
    const char* line3
);

void setText(
    const char* line1,
    const char* line2,
    const char* line3
);

void clearSetText();

void displaySetWifiIcon(bool visible, bool connected);

// ============================
// LCD Sleep / Wakeup
// ============================
void displaySleep();
void displayWakeup();
void switchToNormalMode();
void switchToClockMode();
#endif