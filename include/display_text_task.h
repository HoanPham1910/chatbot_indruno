#pragma once

#include <Arduino.h>

void startDisplayTextTask();

// Chuẩn bị answer để chạy subtitle streaming
void displayTextPrepareStreaming(const char* answer);

// Bắt đầu chạy text khi loa bắt đầu phát
void displayTextStartStreaming();

// Báo cho text task biết I2S vừa phát thêm bao nhiêu PCM byte
void displayTextOnPcmPlayed(size_t bytes);

// Dừng text khi phát xong
void displayTextStopStreaming();

void displayTextClear();


// =====================================================
// Giữ lại API cũ để code cũ không lỗi compile
// Nhưng nếu dùng kiểu streaming mới thì không cần gọi nữa
// =====================================================
void displayTextPrepareAnswer(const char* answer, int totalChunks);
void displayTextShowChunk(int chunkIndex);