#pragma once

#include <Arduino.h>
#include <WebSocketsClient.h>

void onWsAudioEvent(WStype_t type, uint8_t* payload, size_t length);
void task_ws_audio(void* param);
void setWsSessionPath(const String& path);