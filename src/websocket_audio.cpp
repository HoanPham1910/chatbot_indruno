#include <Arduino.h>
#include <string.h>

#include "config.h"
#include "globals.h"
#include "websocket_audio.h"
#include "display_text_task.h"



static int wsAudioChunkIndex = 0;
//  * File khai báo phần nhận audio từ server qua WebSocket.
void setWsSessionPath(const String& path) {
    taskENTER_CRITICAL(&wsPathMux);

    strncpy(wsSessionPath, path.c_str(), sizeof(wsSessionPath) - 1);
    wsSessionPath[sizeof(wsSessionPath) - 1] = '\0';

    taskEXIT_CRITICAL(&wsPathMux);
}
void onWsAudioEvent(WStype_t type, uint8_t* payload, size_t length) {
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
void task_ws_audio(void* param) {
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
        SystemBusyBegin();
        wsAudio.disconnect();
        wsAudio.begin(SERVER_HOST, SERVER_PORT, path);
        wsAudio.onEvent(onWsAudioEvent);
        wsAudio.setReconnectInterval(0);
        wsAudio.enableHeartbeat(0, 0, 0);

        while (!wsAudioDone) {
            wsAudio.loop();
            vTaskDelay(pdMS_TO_TICKS(1));
        }

        wsAudio.disconnect();

        wsAudioActive = false;
        SystemBusyEnd();

        Serial.println("[WS] Session done");
    }
}