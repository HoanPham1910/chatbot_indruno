#include <Arduino.h>
#include <string.h>

#include "config.h"
#include "globals.h"
#include "websocket_audio.h"
#include "display_text_task.h"

// =====================================================
// CONFIG
// =====================================================
#define WS_SESSION_TIMEOUT_MS  15000
#define WS_STALL_TIMEOUT_MS    8000

static int wsAudioChunkIndex = 0;

// =====================================================
// SESSION PATH
// =====================================================
void setWsSessionPath(const String& path) {
    taskENTER_CRITICAL(&wsPathMux);
    strncpy(wsSessionPath, path.c_str(), sizeof(wsSessionPath) - 1);
    wsSessionPath[sizeof(wsSessionPath) - 1] = '\0';
    taskEXIT_CRITICAL(&wsPathMux);
}

// =====================================================
// WS EVENT CALLBACK
// =====================================================
static void onWsAudioEvent(WStype_t type, uint8_t* payload, size_t length) {
    switch (type) {
        case WStype_CONNECTED:
            Serial.println("[WS] Connected");
            wsAudioChunkIndex = 0;
            break;

        case WStype_BIN: {
            size_t totalSent = 0;

            while (totalSent < length) {
                size_t sent = xStreamBufferSend(
                    s_streambuf_audio,
                    payload + totalSent,
                    length - totalSent,
                    pdMS_TO_TICKS(200)
                );

                if (sent > 0) {
                    totalSent += sent;
                } else {
                    vTaskDelay(pdMS_TO_TICKS(10));
                }
            }

            wsAudioChunkIndex++;
            break;
        }

        case WStype_DISCONNECTED:
            Serial.println("[WS] Disconnected");
            wsAudioDone = true;
            break;

        case WStype_ERROR:
            Serial.println("[WS] Error");
            wsAudioDone = true;
            break;

        default:
            break;
    }
}

// =====================================================
// WS AUDIO TASK
// =====================================================
void task_ws_audio(void* param) {
    // Register config ONCE — before any begin() call
    wsAudio.onEvent(onWsAudioEvent);
    wsAudio.setReconnectInterval(0);
    wsAudio.enableHeartbeat(0, 0, 0);

    while (true) {
        xEventGroupWaitBits(
            EventGroupI2S,
            START_AUDIO_BIT,
            pdTRUE,
            pdTRUE,
            portMAX_DELAY
        );

        char path[128];

        taskENTER_CRITICAL(&wsPathMux);
        strncpy(path, wsSessionPath, sizeof(path) - 1);
        path[sizeof(path) - 1] = '\0';
        taskEXIT_CRITICAL(&wsPathMux);

        Serial.printf("[WS] Connecting → %s\n", path);

        wsAudioDone = false;
        wsAudioActive = true;
        wsAudioChunkIndex = 0;
        SystemBusyBegin();

        wsAudio.disconnect();
        vTaskDelay(pdMS_TO_TICKS(50));
        wsAudio.begin(SERVER_HOST, SERVER_PORT, path);

        uint32_t sessionStartMs = millis();
        uint32_t lastDataMs     = sessionStartMs;
        int      lastChunkCnt   = 0;

        while (!wsAudioDone) {
            wsAudio.loop();

            int curChunks = wsAudioChunkIndex;
            if (curChunks != lastChunkCnt) {
                lastDataMs   = millis();
                lastChunkCnt = curChunks;
            }

            uint32_t now = millis();

            // Overall session timeout
            if ((now - sessionStartMs) > WS_SESSION_TIMEOUT_MS ||
                // Stall timeout after receiving at least one chunk
                (curChunks > 0 && (now - lastDataMs) > WS_STALL_TIMEOUT_MS)) {
                Serial.printf("[WS] Timeout (chunks=%d)\n", curChunks);
                wsAudioDone = true;
                break;
            }

            vTaskDelay(pdMS_TO_TICKS(1));
        }

        wsAudio.disconnect();
        vTaskDelay(pdMS_TO_TICKS(50));

        wsAudioActive = false;
        SystemBusyEnd();

        Serial.printf("[WS] Done (chunks=%d)\n", wsAudioChunkIndex);
    }
}
