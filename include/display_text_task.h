#pragma once

#include <Arduino.h>

void startDisplayTextTask();

void displayTextPrepareAnswer(const char* answer, int totalChunks);
void displayTextShowChunk(int chunkIndex);
void displayTextClear();

void displayTextPrepareStreaming(const char* answer);
void displayTextStartStreaming();
void displayTextOnPcmPlayed(uint32_t pcmBytes);

void displayTextAddPcmBytes(uint32_t pcmBytes);
void displayTextSetPcmBytes(uint32_t pcmBytes);
void displayTextStopStreaming();