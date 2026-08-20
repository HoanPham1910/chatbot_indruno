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
#include "ota.h"
#include "HW335.h"
#include "hw335_task.h"
#include "wakeword_task.h"

// =====================================================
// TASK HANDLES
// =====================================================
TaskHandle_t hDisplay   = NULL;
TaskHandle_t hRecord    = NULL;
TaskHandle_t hUpload    = NULL;
TaskHandle_t hButton    = NULL;
TaskHandle_t hI2S       = NULL;
TaskHandle_t hWS        = NULL;
TaskHandle_t hReminder  = NULL;
TaskHandle_t hNetwork   = NULL;
TaskHandle_t hDeviceCmd = NULL;
TaskHandle_t hHeartbeat = NULL;

void TaskDeviceCommand(void* pv)
{
    int heartbeatTick = 0;
    int lastBars = -1;

    while (true)
    {
        if (Serial.available()) {
            char cmd = Serial.read();
            if (cmd == '1') toggleSleepScreen();
        }
        if (WiFi.isConnected()) {
            // Network monitor (thay TaskNetworkMonitor)
            int rssi = WiFi.RSSI();
            int bars = getWifiBars(rssi);
            wifiBars = bars;
            Serial.printf("[NET] RSSI: %d dBm | Bars: %d\n", rssi, bars);
            if (bars != lastBars) {
                displaySetWifiIcon(true, true);
                lastBars = bars;
            }
            
            // Device command — mỗi 3s
            checkDeviceCommand(SERVER_HOST, SERVER_PORT);

            // Heartbeat — mỗi 30s (10 tick × 3s)
            heartbeatTick++;
            if (heartbeatTick >= 10) {
                heartbeatTick = 0;
                sendHeartbeat(SERVER_HOST, SERVER_PORT);
            }
        } else {
            wifiBars = 0;
            if (lastBars != 0) {
                displaySetWifiIcon(true, false);
                lastBars = 0;
            }
        }

        vTaskDelay(pdMS_TO_TICKS(3000));
    }
}

void TaskHeartbeat(void* pv)
{
    while (true)
    {
        if (WiFi.isConnected())
            sendHeartbeat(SERVER_HOST, SERVER_PORT);
        vTaskDelay(pdMS_TO_TICKS(10000));
    }
}


#define CREATE_TASK_PSRAM(func, name, stack_size, prio, handle, core) do { \
    StackType_t  *_stack = (StackType_t*)heap_caps_malloc((stack_size) * sizeof(StackType_t), MALLOC_CAP_SPIRAM); \
    StaticTask_t *_tcb   = (StaticTask_t*)heap_caps_malloc(sizeof(StaticTask_t), MALLOC_CAP_INTERNAL); \
    assert(_stack && _tcb); \
    (handle) = xTaskCreateStaticPinnedToCore(func, name, stack_size, NULL, prio, _stack, _tcb, core); \
    assert(handle); \
} while(0)
// =====================================================
// SETUP FULL — production
// =====================================================
void setup()
{
    Serial.begin(115200);
    delay(1000);
    Serial.println();
    Serial.println("===== SETUP START =====");

    // 1. Cấp RAM buffer
    s_mic_buf  = (uint8_t*)heap_caps_malloc(BUF_SIZE_MIC,      MALLOC_CAP_SPIRAM);
    s_wav_buff = (uint8_t*)heap_caps_malloc(BUF_SIZE_MIC + 44, MALLOC_CAP_SPIRAM);
    assert(s_mic_buf && s_wav_buff);

    uint8_t* record_buf = (uint8_t*)heap_caps_malloc(BUF_SIZE_MIC * 2, MALLOC_CAP_SPIRAM);
    uint8_t* audio_buf  = (uint8_t*)heap_caps_malloc(BUF_SIZE_AUDIO,   MALLOC_CAP_SPIRAM);
    assert(record_buf && audio_buf);

    s_streambuf_record = xStreamBufferCreateStatic(BUF_SIZE_MIC * 2, 1, record_buf, &s_streambuf_record_struct);
    s_streambuf_audio  = xStreamBufferCreateStatic(BUF_SIZE_AUDIO,   1, audio_buf,  &s_streambuf_audio_struct);
    assert(s_streambuf_record && s_streambuf_audio);

    EventGroupI2S = xEventGroupCreate();
    assert(EventGroupI2S);
    ESP_LOGI(TAG, "[RAM-1] After buffers  DRAM: %lu", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));

    HW335_Init();
    HW335_WifiConnecting();

    CREATE_TASK_PSRAM(TaskRGB, "rgb", 2048, 1, hRGB, 0);

    // 2. Display
    initDisplay();
    CREATE_TASK_PSRAM(TaskDisplayAvatar, "display", 8192, 1, hDisplay, 0);
    displayTaskHandle = hDisplay;
    startDisplayTextTask();
    
    ESP_LOGI(TAG, "[RAM-2] After display   DRAM: %lu", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));

    // 3. I2S + SPIFFS
    setupI2S();
    ESP_LOGI(TAG, "[RAM-3] After I2S  DRAM: %lu", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));

    startWakeWordTask();
    ESP_LOGI(TAG, "[RAM-WW] After WW  DRAM: %lu", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));

    setText("", "Đang kết nối thiết bị", "...");
    if (!initVoiceFS()) {
        Serial.println("[VOICE] Init voice FS failed");
        setText("", "Kết nối thiết bị", "thất bại");
    }

    // 4. WiFi
    Serial.println("[WIFI] Init WiFi config...");
    setText("", "Đang kết nối WiFi", "...");
    HW335_WifiConnecting();
    lastActivityMs = millis();
    if (!initWiFiConfig()) {
        Serial.println("[WIFI] Config portal running...");
        while (true) delay(1000);
    }

    Serial.println("[WIFI] Ready");
    HW335_WifiConnected();
    displaySetWifiIcon(true, true);
    ESP_LOGI(TAG, "[RAM-4] After WiFi      DRAM: %lu", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));

    // 5. Device key
    setText("", "Đang kết nối Server", "...");
    lastActivityMs = millis(); 
    if (!initDeviceKey(SERVER_HOST, SERVER_PORT)) {
        Serial.println("[FATAL] Cannot init device key");
        while (true) delay(1000);
    }
    ESP_LOGI(TAG, "[RAM-5] After deviceKey DRAM: %lu", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));

    // 6. Clear device key
    Serial.println("Press q within 5 seconds to release and clear device key...");
    {
        unsigned long startWait = millis();
        while (millis() - startWait < 5000) {
            if (Serial.available()) {
                char c = Serial.read();
                if (c == 'q' || c == 'Q') {
                    Serial.println("[DEVICE] Releasing key on server and clearing flash...");
                    bool ok = clearDeviceKeyFull(SERVER_HOST, SERVER_PORT);
                    if (ok) {
                        Serial.println("[DEVICE] Key released, restarting...");
                        delay(1000);
                        ESP.restart();
                    } else {
                        Serial.println("[DEVICE] Clear failed");
                    }
                }
            }
            delay(10);
        }
    }
    ESP_LOGI(TAG, "[RAM-6] After tasks     DRAM: %lu", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));

    // 7. Opus + voice
    initOpusDecoder();
    initVoiceFS();
    playSuccessVoice();
    delay(1000);

    clearSetText();
    displaySetText("Sẵn sàng V4.0", "Nhấn nút để nói", "");

    ESP_LOGI(TAG, "Free DRAM : %lu bytes", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    ESP_LOGI(TAG, "Free PSRAM: %lu bytes", heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    ESP_LOGI(TAG, "[RAM-7] After OTA       DRAM: %lu", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));

    // 8. Tasks — tất cả stack từ PSRAM
    CREATE_TASK_PSRAM(recordTask,        "record",     4096,  3, hRecord,    1);
    CREATE_TASK_PSRAM(TaskUpload,        "upload",     16384, 2, hUpload,    1);
    CREATE_TASK_PSRAM(TaskButton,        "btn",        2048,  3, hButton,    0);
    CREATE_TASK_PSRAM(task_i2s_writer,   "i2s",        4096,  5, hI2S,       1);
    CREATE_TASK_PSRAM(task_ws_audio,     "ws",         4096,  3, hWS,        0);
    CREATE_TASK_PSRAM(TaskReminderPoll,  "reminder",   4096,  2, hReminder,  0);
    CREATE_TASK_PSRAM(TaskDeviceCommand, "device_cmd", 8192,  1, hDeviceCmd, 0);
    startOTATask();
    lastActivityMs = millis();
    systemInitDone = true; 
    startSleepRotateTask();
    ESP_LOGI(TAG, "Free DRAM : %lu bytes", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    ESP_LOGI(TAG, "Free PSRAM: %lu bytes", heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    Serial.println("===== SETUP DONE =====");
    HW335_Playing();
}

void loop()
{
    vTaskDelay(portMAX_DELAY);
}






// Xài Static Task Allocation và PSRAM-backed stack.

// heap_caps_malloc(stack_size, MALLOC_CAP_SPIRAM)
//     → cấp N bytes từ PSRAM (8MB)
//     → trả về pointer _stack

// heap_caps_malloc(sizeof(StaticTask_t), MALLOC_CAP_INTERNAL)  
//     → cấp ~200 bytes từ DRAM
//     → trả về pointer _tcb

// xTaskCreateStaticPinnedToCore(func, name, stack_size, NULL, prio, _stack, _tcb, core)
//     → FreeRTOS nhận _tcb và _stack từ bạn
//     → KHÔNG tự malloc gì thêm
//     → ghi task metadata vào _tcb (DRAM)
//     → dùng _stack (PSRAM) làm call stack khi task chạy