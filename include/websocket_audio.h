#pragma once

#include <Arduino.h>
#include <WebSocketsClient.h>

void task_ws_audio(void* param);
void setWsSessionPath(const String& path);