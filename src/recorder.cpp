#include <Arduino.h>
#include "driver/i2s.h"
#include "esp_log.h"

#include "config.h"
#include "globals.h"
#include "recorder.h"


//  * File khai báo task ghi âm microphone.
void recordTask(void* param) {
    const size_t CHUNK_BYTES = 1024;

    while (true) {
        xEventGroupWaitBits(
            EventGroupI2S,
            START_RECORD_BIT,
            pdFALSE,
            pdTRUE,
            portMAX_DELAY
        );

        if (mute_mic) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        i2s_zero_dma_buffer(I2S_NUM_MIC);

        Serial.println("[REC] Recording...");

        size_t totalBytes = 0;

        while (xEventGroupGetBits(EventGroupI2S) & START_RECORD_BIT) {
            if (totalBytes + CHUNK_BYTES > BUF_SIZE_MIC) {
                Serial.println("[REC] Buffer full, stopping early");
                break;
            }

            size_t bytesRead = 0;

            i2s_read(
                I2S_NUM_MIC,
                s_mic_buf + totalBytes,
                CHUNK_BYTES,
                &bytesRead,
                pdMS_TO_TICKS(100)
            );

            totalBytes += bytesRead;
        }

        Serial.printf(
            "[REC] Stopped — %u bytes (%.1f s)\n",
            totalBytes,
            (float)totalBytes / (SAMPLE_RATE_MIC * 2)
        );

        if (totalBytes < CHUNK_BYTES) continue;

        size_t sent = xStreamBufferSend(
            s_streambuf_record,
            s_mic_buf,
            totalBytes,
            pdMS_TO_TICKS(500)
        );

        if (sent < totalBytes) {
            ESP_LOGW(TAG, "Stream buffer full, dropped %u bytes", totalBytes - sent);
        }
    }
}