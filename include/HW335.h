#pragma once

#include <Arduino.h>


void HW335_Init();

void HW335_Red();
void HW335_Green();
// void HW335_Blue();
void HW335_Off();

void HW335_SetColor(uint8_t r, uint8_t g, uint8_t b);

void HW335_WifiConnecting();
void HW335_WifiConnected();
void HW335_Record();
void HW335_Playing();
void HW335_OTA();
bool HW335_LedSequence();
