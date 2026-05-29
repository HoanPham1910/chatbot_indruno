#include <Arduino.h>
#include "WiFi.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#include "config.h"
#include "globals.h"

#include "device_key.h"
#include "audio_i2s.h"
#include "websocket_audio.h"
#include "recorder.h"
#include "upload_task.h"
#include "button_task.h"
#include "reminder_task.h"
#include "wifi_config.h"
#include "voice_player.h"
#include "display_task.h"
#include "display_text_task.h"
// Credentials
const char* ssid     = "CISAT";
const char* password = "09091981";
// const char* groqApiKey = "gsk_xxx";

TaskHandle_t hDisplay  = NULL;
TaskHandle_t hRecord   = NULL;
TaskHandle_t hUpload   = NULL;
TaskHandle_t hButton   = NULL;
TaskHandle_t hI2S      = NULL;
TaskHandle_t hWS       = NULL;
TaskHandle_t hReminder = NULL;


void TaskMonitor(void* pv) {
    while (true) {
        Serial.println();
        Serial.println("========== TASK / RAM MONITOR ==========");

        Serial.printf("[HEAP] Free internal : %lu\n", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        Serial.printf("[HEAP] Min internal  : %lu\n", heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
        Serial.printf("[HEAP] Free PSRAM    : %lu\n", heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        Serial.printf("[HEAP] Min PSRAM     : %lu\n", heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM));

        if (hDisplay)  Serial.printf("[STACK] display  : %u bytes left\n", uxTaskGetStackHighWaterMark(hDisplay));
        if (hRecord)   Serial.printf("[STACK] record   : %u bytes left\n", uxTaskGetStackHighWaterMark(hRecord));
        if (hUpload)   Serial.printf("[STACK] upload   : %u bytes left\n", uxTaskGetStackHighWaterMark(hUpload));
        if (hButton)   Serial.printf("[STACK] button   : %u bytes left\n", uxTaskGetStackHighWaterMark(hButton));
        if (hI2S)      Serial.printf("[STACK] i2s      : %u bytes left\n", uxTaskGetStackHighWaterMark(hI2S));
        if (hWS)       Serial.printf("[STACK] ws       : %u bytes left\n", uxTaskGetStackHighWaterMark(hWS));
        if (hReminder) Serial.printf("[STACK] reminder : %u bytes left\n", uxTaskGetStackHighWaterMark(hReminder));

        Serial.println("========================================");

        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

void setup() {
    Serial.begin(115200);

    delay(1000);

    Serial.println();
    Serial.println("===== SETUP START =====");

    // =====================================================
    // 1. Cấp RAM buffer
    // =====================================================
    s_mic_buf = (uint8_t*)heap_caps_malloc(
        BUF_SIZE_MIC,
        MALLOC_CAP_SPIRAM
    );

    s_wav_buff = (uint8_t*)heap_caps_malloc(
        BUF_SIZE_MIC + 44,
        MALLOC_CAP_SPIRAM
    );

    assert(s_mic_buf && s_wav_buff);

    s_streambuf_record = xStreamBufferCreate(BUF_SIZE_MIC * 2, 1);
    s_streambuf_audio  = xStreamBufferCreate(BUF_SIZE_AUDIO, 1);

    assert(s_streambuf_record && s_streambuf_audio);

    EventGroupI2S = xEventGroupCreate();

    assert(EventGroupI2S);

    initDisplay();

    xTaskCreatePinnedToCore(
        TaskDisplayAvatar,
        "display",
        8 * 1024,
        NULL,
        1,
        &displayTaskHandle,
        0
    );
    startDisplayTextTask();

    // =====================================================
    // 2. Init I2S audio + SPIFFS voice
    // Chỉ chuẩn bị, KHÔNG phát voice trong main
    // =====================================================
    setupI2S();

    if (!initVoiceFS()) {
        Serial.println("[VOICE] Init voice FS failed");
    }

    // =====================================================
    // 3. Kiểm tra WiFi config
    // Nếu chưa có WiFi, initWiFiConfig() sẽ vào portal.
    // Voice sẽ phát bên trong wifi_config.cpp
    // =====================================================
    Serial.println("[WIFI] Init WiFi config...");

    if (!initWiFiConfig()) {
        Serial.println("[WIFI] Config portal running...");

        while (true) {
            delay(1000);
        }
    }

    Serial.println("[WIFI] Ready");

    // =====================================================
    // 4. Lấy device_key sau khi WiFi đã sẵn sàng
    // =====================================================
    if (!initDeviceKey(SERVER_HOST, SERVER_PORT)) {
        Serial.println("[FATAL] Cannot init device key");

        while (true) {
            delay(1000);
        }
    }

    Serial.println("Press q within 5 seconds to release and clear device key...");

    unsigned long startWait = millis();

    while (millis() - startWait < 5000) {
        if (Serial.available()) {
            char c = Serial.read();

            if (c == 'q' || c == 'Q') {
                Serial.println("[DEVICE] Releasing key on server and clearing flash...");

                bool ok = clearDeviceKeyFull(SERVER_HOST, SERVER_PORT);

                if (ok) {
                    Serial.println("[DEVICE] Key released from server and cleared from flash");
                    Serial.println("[DEVICE] Restarting...");

                    delay(1000);

                    ESP.restart();
                } else {
                    Serial.println("[DEVICE] Clear failed");
                    Serial.println("[DEVICE] Key still kept in flash to avoid server mismatch");
                }
            }
        }

        delay(10);
    }

    // =====================================================
    // 5. Init Opus decoder
    // =====================================================
    initOpusDecoder();

    ESP_LOGI(TAG, "Free DRAM : %lu bytes", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    ESP_LOGI(TAG, "Free PSRAM: %lu bytes", heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

    // =====================================================
    // 6. Tạo task chính
    // =====================================================
    xTaskCreatePinnedToCore(recordTask,        "record",        4096,      NULL, 3, &hRecord,   1);
    xTaskCreatePinnedToCore(TaskUpload,        "upload",        64 * 1024, NULL, 2, &hUpload,   1);
    xTaskCreatePinnedToCore(TaskButton,        "btn",           2048,      NULL, 5, &hButton,   0);
    xTaskCreatePinnedToCore(task_i2s_writer,   "i2s",           32768,     NULL, 5, &hI2S,      1);
    xTaskCreatePinnedToCore(task_ws_audio,     "ws",            8192,      NULL, 3, &hWS,       0);
    xTaskCreatePinnedToCore(TaskReminderPoll,  "reminder_poll", 8192,      NULL, 2, &hReminder, 0);
    xTaskCreatePinnedToCore(TaskMonitor, "monitor", 4096, NULL, 1, NULL, 0); 
    Serial.println("===== SETUP DONE =====");
}

void loop() {
    vTaskDelay(portMAX_DELAY);
}