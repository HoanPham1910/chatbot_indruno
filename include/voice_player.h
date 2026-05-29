#pragma once

#include <Arduino.h>
#include <FS.h>

bool initVoiceFS();
void listSpiffsFiles();
void playVoiceFile(const char* path);
void playWifiConfigVoice();

bool isVoicePlaying();