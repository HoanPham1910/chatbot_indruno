#include <Arduino.h>
#include <math.h>
#include "esp_heap_caps.h"
#include "esp_psram.h"
#include "driver/i2s.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "SPIFFS.h"
extern "C"
{
#include "esp_afe_sr_iface.h"
#include "esp_afe_sr_models.h"
#include "esp_afe_config.h"
#include "esp_wn_iface.h"
#include "esp_wn_models.h"
#include "esp_mn_iface.h"
#include "esp_mn_models.h"
#include "esp_mn_speech_commands.h"
}

#include "config.h"
#include "globals.h"
#include "wakeword_task.h"
#include "display_task.h"
#include "display_text_task.h"
#include "hw335_task.h"
#include "voice_player.h"

// =====================================================
// TASK HANDLES
// =====================================================
TaskHandle_t hWWFeed  = NULL;
TaskHandle_t hWWFetch = NULL;

// =====================================================
// STATIC STATE
// =====================================================
static const esp_afe_sr_iface_t  *s_afeHandle = NULL;
static esp_afe_sr_data_t         *s_afeData   = NULL;
static const esp_mn_iface_t      *s_multinet  = NULL;
static model_iface_data_t        *s_mnData    = NULL;

// =====================================================
// FEED TASK — reads I2S mic, applies gain, feeds AFE
// Core 0, priority 5
// =====================================================
// static void wakeword_feed_task(void *arg)
// {
//     // MultiNet mn7 cần chunk 480 samples (30ms @ 16kHz)
//     const int CHUNK = 480;
//     int16_t *buf = (int16_t*)heap_caps_malloc(CHUNK * sizeof(int16_t), MALLOC_CAP_INTERNAL);
//     if (!buf) { vTaskDelete(NULL); return; }

//     while (true) {
//         size_t bytes_read = 0;
//         i2s_read(I2S_NUM_MIC, buf, CHUNK * sizeof(int16_t), &bytes_read, portMAX_DELAY);
//         if (bytes_read == 0) continue;

//         // Gain
//         for (int i = 0; i < CHUNK; i++) {
//             int32_t v = (int32_t)buf[i] * 4;
//             buf[i] = v > 32767 ? 32767 : (v < -32768 ? -32768 : (int16_t)v);
//         }

//         // Feed thẳng vào MultiNet — không qua AFE
//         esp_mn_state_t state = s_multinet->detect(s_mnData, buf);

//         if (state == ESP_MN_STATE_DETECTED) {
//             esp_mn_results_t *res = s_multinet->get_results(s_mnData);
//             if (res && res->num > 0) {
//                 Serial.printf("[WW] Detected: %s\n", res->string);
//                 // trigger action
//             }
//             s_multinet->clean(s_mnData);
//         } else if (state == ESP_MN_STATE_TIMEOUT) {
//             s_multinet->clean(s_mnData);
//         }
//     }
// }
static void wakeword_feed_task(void *arg)
{
    int chunk  = s_afeHandle->get_feed_chunksize(s_afeData);
    int ch_num = s_afeHandle->get_feed_channel_num(s_afeData);
    int buf_sz = chunk * ch_num;

    int16_t *buf = (int16_t*)heap_caps_malloc(buf_sz * sizeof(int16_t), MALLOC_CAP_INTERNAL);
    if (!buf) { vTaskDelete(NULL); return; }

    while (true) {
        size_t bytes_read = 0;
        i2s_read(I2S_NUM_MIC, buf, buf_sz * sizeof(int16_t), &bytes_read, portMAX_DELAY);
        if (bytes_read == 0) continue;

        for (int i = 0; i < buf_sz; i++) {
            int32_t v = (int32_t)buf[i] * 4;
            buf[i] = v > 32767 ? 32767 : (v < -32768 ? -32768 : (int16_t)v);
        }
        s_afeHandle->feed(s_afeData, buf);
    }
}
// =====================================================
// FETCH TASK — MultiNet always listening, no wake word
// Core 1, priority 5
// =====================================================
// static void wakeword_fetch_task(void *arg)
// {
//     Serial.println("[WW] Fetch task started — MultiNet always listening");

//     while (true) {
//         afe_fetch_result_t *res = s_afeHandle->fetch(s_afeData);
//         if (!res || res->ret_value == ESP_FAIL) continue;
//         if (!res->data) continue;

//         esp_mn_state_t mn_state = s_multinet->detect(s_mnData, res->data);

//         if (mn_state == ESP_MN_STATE_DETECTED) {
//             esp_mn_results_t *result = s_multinet->get_results(s_mnData);
//             if (result && result->num > 0) {
//                 Serial.printf("[WW] Command ID=%d phrase=%s\n",
//                     result->command_id[0], result->string);
//                 displayWakeup();
//                 mute_mic = true;
//                 displaySetVideoPlaying(true);
//                 playVoiceFile("/voice/wakeword.pcm");
//                 displaySetVideoPlaying(false);
//                 mute_mic = false;
//             }
//             s_multinet->clean(s_mnData);
//         }
//         else if (mn_state == ESP_MN_STATE_TIMEOUT) {
//             Serial.println("[WW] Timeout, re-listening");
//             s_multinet->clean(s_mnData);
//         }
//     }
// }
static void wakeword_fetch_task(void *arg)
{
    while (true) {
        afe_fetch_result_t *res = s_afeHandle->fetch(s_afeData);
        if (!res || res->ret_value == ESP_FAIL) continue;

        esp_mn_state_t mn_state = s_multinet->detect(s_mnData, res->data);

        if (mn_state == ESP_MN_STATE_DETECTED) {
            esp_mn_results_t *result = s_multinet->get_results(s_mnData);
            if (result && result->num > 0) {
                Serial.printf("[WW] Detected: ID=%d phrase=%s\n",
                    result->command_id[0], result->string);

                displayWakeup();
                mute_mic = true;
                displaySetVideoPlaying(true);
                playVoiceFile("/voice/wakeword.opus");  // path đúng với SPIFFS của bạn
                displaySetVideoPlaying(false);
                mute_mic = false;
            }
            s_multinet->clean(s_mnData);
        } else if (mn_state == ESP_MN_STATE_TIMEOUT) {
            s_multinet->clean(s_mnData);
        }
    }
}
// =====================================================
// PUBLIC INIT — gọi thẳng từ setup(), không dùng task wrapper
// Phải gọi SAU setupI2S() và TRƯỚC startOTATask()
// =====================================================
// void startWakeWordTask()
// {
//     Serial.printf("[WW] DRAM free : %lu\n", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
//     Serial.printf("[WW] PSRAM free: %lu\n", heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

//     srmodel_list_t *models = esp_srmodel_init("model");
//     if (!models) { Serial.println("[WW] MODEL FAIL"); return; }

//     char *mn_name = esp_srmodel_filter(models, ESP_MN_PREFIX, NULL);
//     if (!mn_name) { Serial.println("[WW] MN NOT FOUND"); return; }
//     Serial.printf("[WW] MultiNet: %s\n", mn_name);

//     // ✅ KHÔNG dùng AFE — MultiNet trực tiếp
//     s_multinet = esp_mn_handle_from_name(mn_name);
//     if (!s_multinet) { Serial.println("[WW] MN HANDLE FAIL"); return; }

//     s_mnData = s_multinet->create(mn_name, 6000);
//     if (!s_mnData) { Serial.println("[WW] MN DATA FAIL"); return; }

//     Serial.printf("[WW] DRAM sau create: %lu\n", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));

//     // Commands
//     esp_mn_commands_alloc(s_multinet, s_mnData);
//     esp_mn_commands_clear();
//     esp_mn_commands_add(1, "hi ute");
    
//     Serial.println("[WW] update...");
//     esp_mn_error_t *err = esp_mn_commands_update();
//     if (err) {
//         Serial.printf("[WW] Command FAIL: %d\n", err->num);
//         return;
//     }
//     Serial.println("[WW] Commands OK");

//     xTaskCreatePinnedToCore(wakeword_feed_task,  "ww_feed",  4096, NULL, 5, &hWWFeed,  0);
//     // xTaskCreatePinnedToCore(wakeword_fetch_task, "ww_fetch", 4096, NULL, 5, &hWWFetch, 1);
// }

void startWakeWordTask()
{
    Serial.printf("[WW] DRAM free : %lu\n", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    Serial.printf("[WW] PSRAM free: %lu\n", heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

    srmodel_list_t *models = esp_srmodel_init("model");
    if (!models) { Serial.println("[WW] MODEL FAIL"); return; }

    char *mn_name = esp_srmodel_filter(models, ESP_MN_PREFIX, NULL);
    if (!mn_name) { Serial.println("[WW] MN NOT FOUND"); return; }
    Serial.printf("[WW] MultiNet: %s\n", mn_name);

    // ✅ GIỮ AFE như test project
    afe_config_t *afe_cfg = afe_config_init("M", models, AFE_TYPE_SR, AFE_MODE_LOW_COST);
    if (!afe_cfg) { Serial.println("[WW] AFE CFG FAIL"); return; }

    afe_cfg->wakenet_init      = false;
    afe_cfg->aec_init          = false;
    afe_cfg->se_init           = false;
    afe_cfg->vad_init          = false;
    afe_cfg->ns_init           = false;
    afe_cfg->agc_init          = false;
    afe_cfg->memory_alloc_mode = AFE_MEMORY_ALLOC_MORE_PSRAM;

    s_afeHandle = esp_afe_handle_from_config(afe_cfg);
    if (!s_afeHandle) { Serial.println("[WW] AFE HANDLE FAIL"); return; }

    s_afeData = s_afeHandle->create_from_config(afe_cfg);
    if (!s_afeData) { Serial.println("[WW] AFE DATA FAIL"); return; }

    s_multinet = esp_mn_handle_from_name(mn_name);
    if (!s_multinet) { Serial.println("[WW] MN HANDLE FAIL"); return; }

    s_mnData = s_multinet->create(mn_name, 6000);
    if (!s_mnData) { Serial.println("[WW] MN DATA FAIL"); return; }

    Serial.printf("[WW] DRAM sau create: %lu\n", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));

    esp_mn_commands_alloc(s_multinet, s_mnData);
    esp_mn_commands_clear();
    esp_mn_commands_add(1, "hi ute");

    Serial.println("[WW] update...");
    esp_mn_error_t *err = esp_mn_commands_update();
    if (err) { Serial.printf("[WW] Command FAIL: %d\n", err->num); return; }
    Serial.println("[WW] Commands OK");
    s_multinet->print_active_speech_commands(s_mnData);

    // Feed task: đọc I2S → feed vào AFE (như test project)
    xTaskCreatePinnedToCore(wakeword_feed_task, "ww_feed",  8192, NULL, 5, &hWWFeed,  0);
    // Fetch task: lấy kết quả từ AFE → detect MultiNet (như test project)
    xTaskCreatePinnedToCore(wakeword_fetch_task, "ww_fetch", 8192, NULL, 5, &hWWFetch, 1);
}