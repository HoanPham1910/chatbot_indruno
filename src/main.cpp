// #include <stdint.h>
// #include <stdbool.h>
// #include <string.h>
// #include "WiFi.h"
// #include "HTTPClient.h"
// #include "driver/i2s.h"
// #include "freertos/FreeRTOS.h"
// #include "freertos/task.h"
// #include "freertos/event_groups.h"
// #include "freertos/stream_buffer.h"
// #include "esp_heap_caps.h"
// #include <WebSocketsClient.h>
// #include "opus.h"
// #include <math.h>
// #include "device_key.h"
// // ── Credentials & Endpoints ────────────────────────────────────────────────
// const char* ssid       = "CISAT";
// const char* password   = "09091981";
// const char* groqApiKey = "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";
// // const char* groqApiKey = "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";
// #define SERVER_HOST  "45.76.152.99"
// #define SERVER_PORT  8019

// // ── Event Bits ─────────────────────────────────────────────────────────────
// #define START_RECORD_BIT  BIT0
// #define START_AUDIO_BIT   BIT1
// #define BOOT_BTN          0
// #define TAG               "main"

// // ── MIC Config ────────────────────────────────────────────────────────────
// #define I2S_NUM_MIC      I2S_NUM_0
// #define I2S_WS_MIC       4
// #define I2S_SCK_MIC      5
// #define I2S_SD_MIC       6
// #define SAMPLE_RATE_MIC  16000
// #define RECORD_SECONDS   10
// #define BUF_SIZE_MIC     (SAMPLE_RATE_MIC * RECORD_SECONDS * 2)

// // ── Audio Out Config ───────────────────────────────────────────────────────
// #define I2S_NUM_AUDIO    I2S_NUM_1
// #define I2S_BCLK_AUDIO   GPIO_NUM_15
// #define I2S_LRC_AUDIO    GPIO_NUM_7
// #define I2S_DOUT_AUDIO   GPIO_NUM_16
// #define BUF_SIZE_AUDIO   (64 * 1024)

// // ── Opus Config ────────────────────────────────────────────────────────────
// #define SAMPLE_RATE_AUDIO    16000
// #define OPUS_SAMPLE_RATE     16000
// #define OPUS_CHANNELS        1
// #define OPUS_FRAME_SIZE      960
// #define OPUS_MAX_FRAME_BYTES 4000
// #define DEVICE_ID "esp32_01"
// // ── Globals ────────────────────────────────────────────────────────────────
// static uint8_t*      s_mic_buf       = NULL;
// static uint8_t*      s_wav_buff      = NULL;
// static OpusDecoder*  s_opus_dec      = NULL;
// static int16_t       s_pcm_out[OPUS_FRAME_SIZE * 2];
// static uint8_t       s_opus_frame_buf[OPUS_MAX_FRAME_BYTES];

// StreamBufferHandle_t s_streambuf_record;
// StreamBufferHandle_t s_streambuf_audio;
// EventGroupHandle_t   EventGroupI2S;
// WebSocketsClient     wsAudio;

// volatile bool wsAudioDone   = false;
// volatile bool wsAudioActive = false;
// volatile bool mute_mic      = false;

// // ── Session path (char[] để safe với critical section) ────────────────────
// static char         wsSessionPath[128] = "/audio/ws/none";
// static portMUX_TYPE wsPathMux          = portMUX_INITIALIZER_UNLOCKED;


// // ── Opus Decoder ───────────────────────────────────────────────────────────
// void initOpusDecoder() {
//     int err;
//     s_opus_dec = opus_decoder_create(OPUS_SAMPLE_RATE, OPUS_CHANNELS, &err);
//     if (err != OPUS_OK || !s_opus_dec)
//         Serial.printf("[OPUS] Create failed: %d\n", err);
//     else
//         Serial.println("[OPUS] Decoder OK");
// }

// // ── I2S Setup ──────────────────────────────────────────────────────────────
// void setupI2S() {
//     i2s_config_t config_mic = {
//         .mode                 = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX),
//         .sample_rate          = SAMPLE_RATE_MIC,
//         .bits_per_sample      = I2S_BITS_PER_SAMPLE_16BIT,
//         .channel_format       = I2S_CHANNEL_FMT_ONLY_LEFT,
//         .communication_format = I2S_COMM_FORMAT_STAND_I2S,
//         .intr_alloc_flags     = 0,
//         .dma_buf_count        = 16,
//         .dma_buf_len          = 1024,
//         .use_apll             = false,
//         .tx_desc_auto_clear   = false,
//     };
//     i2s_driver_install(I2S_NUM_MIC, &config_mic, 0, NULL);
//     i2s_pin_config_t pins_mic = {
//         .bck_io_num   = I2S_SCK_MIC,
//         .ws_io_num    = I2S_WS_MIC,
//         .data_out_num = I2S_PIN_NO_CHANGE,
//         .data_in_num  = I2S_SD_MIC,
//     };
//     i2s_set_pin(I2S_NUM_MIC, &pins_mic);

//     i2s_config_t config_audio = {
//         .mode                 = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
//         .sample_rate          = SAMPLE_RATE_AUDIO,
//         .bits_per_sample      = I2S_BITS_PER_SAMPLE_16BIT,
//         .channel_format       = I2S_CHANNEL_FMT_ONLY_LEFT,
//         .communication_format = I2S_COMM_FORMAT_STAND_I2S,
//         .intr_alloc_flags     = ESP_INTR_FLAG_LEVEL1,
//         .dma_buf_count        = 8,
//         .dma_buf_len          = 1024,
//         .use_apll             = false,
//         .tx_desc_auto_clear   = true,
//     };
//     i2s_driver_install(I2S_NUM_AUDIO, &config_audio, 0, NULL);
//     i2s_pin_config_t pins_audio = {
//         .mck_io_num   = I2S_PIN_NO_CHANGE,
//         .bck_io_num   = I2S_BCLK_AUDIO,
//         .ws_io_num    = I2S_LRC_AUDIO,
//         .data_out_num = I2S_DOUT_AUDIO,
//         .data_in_num  = I2S_PIN_NO_CHANGE,
//     };
//     i2s_set_pin(I2S_NUM_AUDIO, &pins_audio);
// }

// // ── WebSocket Callback ─────────────────────────────────────────────────────
// void onWsAudioEvent(WStype_t type, uint8_t* payload, size_t length) {
//     switch (type) {
//     case WStype_CONNECTED:
//         Serial.println("[WS] Connected");
//         break;
//     case WStype_BIN:
//         xStreamBufferSend(s_streambuf_audio, payload, length, pdMS_TO_TICKS(20));
//         break;
//     case WStype_DISCONNECTED:
//         Serial.println("[WS] Disconnected");
//         wsAudioDone = true;
//         break;
//     case WStype_ERROR:
//         Serial.println("[WS] Error");
//         wsAudioDone = true;
//         break;
//     default:
//         break;
//     }
// }

// void playBellTone() {
//     const int    SAMPLE_RATE = 16000;
//     const float  FREQ_HZ     = 1047.0f;   // tần số chuông (La5)
//     const float  DURATION_S  = 0.3f;     // độ dài mỗi tiếng bíp
//     const int    REPEAT      = 10;        // số lần bíp
//     const int    GAP_MS      = 300;      // khoảng lặng giữa các bíp
//     const float  GAIN        = 1.0f;     // 0.0 – 1.0

//     int samples = (int)(SAMPLE_RATE * DURATION_S);
//     int16_t* buf = (int16_t*)heap_caps_malloc(samples * sizeof(int16_t), MALLOC_CAP_SPIRAM);
//     if (!buf) return;

//     // Tạo sine wave với envelope (fade-in / fade-out) cho tiếng chuông mượt
//     for (int i = 0; i < samples; i++) {
//         float t       = (float)i / SAMPLE_RATE;
//         float env     = 1.0f;

//         // fade-in 10ms
//         if (i < SAMPLE_RATE * 0.01f)
//             env = (float)i / (SAMPLE_RATE * 0.01f);
//         // fade-out 50ms cuối
//         else if (i > samples - SAMPLE_RATE * 0.05f)
//             env = (float)(samples - i) / (SAMPLE_RATE * 0.05f);

//         buf[i] = (int16_t)(sinf(2.0f * M_PI * FREQ_HZ * t) * 32767.0f * GAIN * env);
//     }

//     size_t written;
//     for (int r = 0; r < REPEAT; r++) {
//         i2s_write(I2S_NUM_AUDIO, buf, samples * sizeof(int16_t), &written, portMAX_DELAY);
//         vTaskDelay(pdMS_TO_TICKS(GAP_MS));
//     }

//     heap_caps_free(buf);

//     // Flush I2S buffer
//     i2s_zero_dma_buffer(I2S_NUM_AUDIO);
//     vTaskDelay(pdMS_TO_TICKS(200));
// }
// // ── Task: WebSocket Audio ──────────────────────────────────────────────────
// void task_ws_audio(void* param) {
//     while (true) {
//         // pdTRUE = xóa bit ngay khi nhận → không bao giờ reconnect lại
//         xEventGroupWaitBits(EventGroupI2S, START_AUDIO_BIT,
//                             pdTRUE,   // clear on exit
//                             pdTRUE, portMAX_DELAY);

//         // Snapshot path ngay sau khi nhận bit
//         char path[128];
//         taskENTER_CRITICAL(&wsPathMux);
//         strncpy(path, wsSessionPath, sizeof(path) - 1);
//         path[sizeof(path) - 1] = '\0';
//         taskEXIT_CRITICAL(&wsPathMux);

//         Serial.printf("[WS] Connecting → %s\n", path);

//         wsAudioDone   = false;
//         wsAudioActive = true;

//         wsAudio.disconnect();                  // đảm bảo không còn kết nối cũ
//         wsAudio.begin(SERVER_HOST, SERVER_PORT, path);
//         wsAudio.onEvent(onWsAudioEvent);
//         wsAudio.setReconnectInterval(0);       // tắt auto-reconnect
//         wsAudio.enableHeartbeat(0, 0, 0);      // tắt ping/pong

//         while (!wsAudioDone) {
//             wsAudio.loop();
//             vTaskDelay(pdMS_TO_TICKS(1));
//         }

//         wsAudio.disconnect();
//         wsAudioActive = false;
//         Serial.println("[WS] Session done");
//     }
// }

// // ── Task: I2S Writer ───────────────────────────────────────────────────────
// void task_i2s_writer(void* arg) {
//     while (true) {
//         // Chờ stream buffer có data (WS task đã nhận và đẩy vào buffer)
//         // Dùng portMAX_DELAY poll trực tiếp thay vì chờ event bit
//         // vì event bit đã bị xóa bởi task_ws_audio
//         while (xStreamBufferBytesAvailable(s_streambuf_audio) < 2 && !wsAudioActive) {
//             vTaskDelay(pdMS_TO_TICKS(10));
//         }

//         // Nếu vẫn không có data sau khi WS active, đợi thêm
//         if (xStreamBufferBytesAvailable(s_streambuf_audio) < 2) {
//             // WS vừa connect, đợi data đến
//             uint32_t waitMs = 0;
//             while (xStreamBufferBytesAvailable(s_streambuf_audio) < 2) {
//                 if (waitMs > 5000) {
//                     Serial.println("[I2S] Timeout waiting for data");
//                     goto idle;
//                 }
//                 vTaskDelay(pdMS_TO_TICKS(10));
//                 waitMs += 10;
//             }
//         }

//         mute_mic = true;
//         Serial.println("[I2S] Playing");

//         // Đệm thêm 400ms trước khi bắt đầu phát
//         {
//             uint32_t waitMs = 0;
//             while (xStreamBufferBytesAvailable(s_streambuf_audio) < 2048) {
//                 if (wsAudioDone || ++waitMs * 5 > 2000) break;
//                 vTaskDelay(pdMS_TO_TICKS(5));
//             }
//         }

//         Serial.println("[I2S] Start playback");
//         while (true) {
//             if (xStreamBufferBytesAvailable(s_streambuf_audio) <= 2) {
//                 if (wsAudioDone) break;
//                 vTaskDelay(pdMS_TO_TICKS(5));
//                 continue;
//             }

//             uint8_t len_buf[2];
//             if (xStreamBufferReceive(s_streambuf_audio, len_buf, 2, pdMS_TO_TICKS(200)) < 2)
//                 continue;

//             uint16_t frame_len = ((uint16_t)len_buf[0] << 8) | len_buf[1];
//             if (frame_len == 0 || frame_len > OPUS_MAX_FRAME_BYTES) {
//                 Serial.printf("[OPUS] Invalid frame_len: %d\n", frame_len);
//                 continue;
//             }

//             if (xStreamBufferReceive(s_streambuf_audio, s_opus_frame_buf, frame_len,
//                                      pdMS_TO_TICKS(500)) < frame_len)
//                 continue;

//             int samples = opus_decode(s_opus_dec, s_opus_frame_buf, frame_len,
//                                       s_pcm_out, OPUS_FRAME_SIZE, 0);
//             if (samples < 0) continue;

//             const float gain = 4.0f;
//             for (int i = 0; i < samples; i++) {
//                 int32_t val = (int32_t)(s_pcm_out[i] * gain);
//                 s_pcm_out[i] = (int16_t)(val > 32767 ? 32767 : val < -32768 ? -32768 : val);
//             }

//             size_t written;
//             i2s_write(I2S_NUM_AUDIO, s_pcm_out, samples * sizeof(int16_t),
//                       &written, portMAX_DELAY);
//         }

//         Serial.println("[I2S] Playback done");
//         xStreamBufferReset(s_streambuf_audio);
//         vTaskDelay(pdMS_TO_TICKS(300));
//         mute_mic = false;
//         Serial.println("[I2S] Mic unmuted");
//         continue;

//         idle:
//         xStreamBufferReset(s_streambuf_audio);
//         mute_mic = false;
//         vTaskDelay(pdMS_TO_TICKS(100));
//     }
// }

// // ── WAV Header ─────────────────────────────────────────────────────────────
// void writeWavHeader(uint8_t* buf, int dataSize) {
//     int total = dataSize + 36;
//     buf[0]='R'; buf[1]='I'; buf[2]='F'; buf[3]='F';
//     buf[4]=total; buf[5]=total>>8; buf[6]=total>>16; buf[7]=total>>24;
//     buf[8]='W'; buf[9]='A'; buf[10]='V'; buf[11]='E';
//     buf[12]='f'; buf[13]='m'; buf[14]='t'; buf[15]=' ';
//     buf[16]=16; buf[17]=0; buf[18]=0; buf[19]=0;
//     buf[20]=1;  buf[21]=0;
//     buf[22]=1;  buf[23]=0;
//     buf[24]=0x80; buf[25]=0x3E; buf[26]=0; buf[27]=0;
//     buf[28]=0x00; buf[29]=0x7D; buf[30]=0; buf[31]=0;
//     buf[32]=2; buf[33]=0;
//     buf[34]=16; buf[35]=0;
//     buf[36]='d'; buf[37]='a'; buf[38]='t'; buf[39]='a';
//     buf[40]=dataSize; buf[41]=dataSize>>8; buf[42]=dataSize>>16; buf[43]=dataSize>>24;
// }

// // ── Task: Record ───────────────────────────────────────────────────────────
// void recordTask(void* param) {
//     const size_t CHUNK_BYTES = 1024;   // đọc từng chunk nhỏ 1024 bytes (~32ms)

//     while (true) {
//         // Chờ nút được nhấn (bit set)
//         xEventGroupWaitBits(EventGroupI2S, START_RECORD_BIT,
//                             pdFALSE,   // KHÔNG xóa bit – TaskButton sẽ xóa khi thả
//                             pdTRUE, portMAX_DELAY);

//         if (mute_mic) {
//             vTaskDelay(pdMS_TO_TICKS(50));
//             continue;
//         }

//         // Xả dữ liệu thừa trong FIFO mic trước khi bắt đầu ghi thật
//         i2s_zero_dma_buffer(I2S_NUM_MIC);
//         Serial.println("[REC] Recording...");

//         size_t totalBytes = 0;

//         // Đọc liên tục trong khi nút vẫn được giữ
//         while (xEventGroupGetBits(EventGroupI2S) & START_RECORD_BIT) {
//             if (totalBytes + CHUNK_BYTES > BUF_SIZE_MIC) {
//                 Serial.println("[REC] Buffer full, stopping early");
//                 break;
//             }
//             size_t bytesRead = 0;
//             i2s_read(I2S_NUM_MIC,
//                      s_mic_buf + totalBytes,
//                      CHUNK_BYTES,
//                      &bytesRead,
//                      pdMS_TO_TICKS(100));
//             totalBytes += bytesRead;
//         }

//         Serial.printf("[REC] Stopped — %u bytes (%.1f s)\n",
//                       totalBytes,
//                       (float)totalBytes / (SAMPLE_RATE_MIC * 2));

//         if (totalBytes < CHUNK_BYTES) continue;   // quá ngắn, bỏ qua

//         size_t sent = xStreamBufferSend(s_streambuf_record,
//                                         s_mic_buf,
//                                         totalBytes,
//                                         pdMS_TO_TICKS(500));
//         if (sent < totalBytes)
//             ESP_LOGW(TAG, "Stream buffer full, dropped %u bytes", totalBytes - sent);
//     }
// }

// // ── Helper: parse JSON string field ───────────────────────────────────────
// static String parseJsonString(const String& json, const char* key) {
//     String search = String("\"") + key + "\":\"";
//     int start = json.indexOf(search);
//     if (start < 0) return "";
//     start += search.length();
//     int end = json.indexOf("\"", start);
//     if (end < 0) return "";
//     return json.substring(start, end);
// }

// // ── Task: Upload / STT / Ask ───────────────────────────────────────────────
// void TaskUpload(void* param) {
//     while (true) {
//         size_t n = xStreamBufferReceive(s_streambuf_record, s_wav_buff + 44,
//                                         BUF_SIZE_MIC, portMAX_DELAY);
//         if (n == 0) continue;

//         writeWavHeader(s_wav_buff, n);
//         size_t wavSize = n + 44;

//         String boundary   = "----ESP32Boundary";
//         String partHeader = "--" + boundary + "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"audio.wav\"\r\nContent-Type: audio/wav\r\n\r\n";
//         String partModel  = "\r\n--" + boundary + "\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\nwhisper-large-v3-turbo\r\n";
//         String partLang   = "--" + boundary + "\r\nContent-Disposition: form-data; name=\"language\"\r\n\r\nvi\r\n";
//         String partEnd    = "--" + boundary + "--\r\n";

//         size_t totalLen = partHeader.length() + wavSize + partModel.length()
//                         + partLang.length() + partEnd.length();
//         uint8_t* body = (uint8_t*)heap_caps_malloc(totalLen, MALLOC_CAP_SPIRAM);
//         if (!body) { ESP_LOGE(TAG, "malloc body failed"); continue; }

//         size_t off = 0;
//         memcpy(body + off, partHeader.c_str(), partHeader.length()); off += partHeader.length();
//         memcpy(body + off, s_wav_buff, wavSize);                     off += wavSize;
//         memcpy(body + off, partModel.c_str(), partModel.length());   off += partModel.length();
//         memcpy(body + off, partLang.c_str(),  partLang.length());    off += partLang.length();
//         memcpy(body + off, partEnd.c_str(),   partEnd.length());

//         HTTPClient httpGroq;
//         httpGroq.begin("https://api.groq.com/openai/v1/audio/transcriptions");
//         httpGroq.addHeader("Authorization", String("Bearer ") + groqApiKey);
//         httpGroq.addHeader("Content-Type", "multipart/form-data; boundary=" + boundary);
//         httpGroq.setTimeout(15000);

//         String transcript = "";
//         int code = httpGroq.POST(body, totalLen);
//         heap_caps_free(body);

//         if (code == 200) {
//             String resp = httpGroq.getString();
//             transcript  = parseJsonString(resp, "text");
//             Serial.println("[STT] " + transcript);
//         } else {
//             ESP_LOGE(TAG, "Groq error: %d", code);
//         }
//         httpGroq.end();
//         if (transcript.length() == 0) continue;

//         transcript.replace("\"", "\\\"");
//         String jsonBody =
//             "{\"question\":\"" + transcript +
//             "\",\"device_id\":\"" + deviceKey + "\"}";

//         HTTPClient httpServer;
//         httpServer.begin("http://" SERVER_HOST ":" + String(SERVER_PORT) + "/ask");
//         httpServer.addHeader("Content-Type", "application/json");
//         httpServer.setTimeout(30000);

//         int code2 = httpServer.POST(jsonBody);
//         if (code2 == 200) {
//             String resp      = httpServer.getString();
//             String sessionId = parseJsonString(resp, "session_id");
//             int idx          = resp.indexOf("\"total_chunks\":");
//             int totalChunks  = (idx >= 0) ? resp.substring(idx + 15).toInt() : 0;

//             Serial.printf("[UPLOAD] session=%s chunks=%d\n",
//                           sessionId.c_str(), totalChunks);

//             if (totalChunks > 0 && sessionId.length() > 0) {
//                 // 1. Ghi path mới vào buffer được bảo vệ
//                 String newPath =
//                     "/audio/ws/" + sessionId +
//                     "?device_id=" + deviceKey;
//                 taskENTER_CRITICAL(&wsPathMux);
//                 strncpy(wsSessionPath, newPath.c_str(), sizeof(wsSessionPath) - 1);
//                 wsSessionPath[sizeof(wsSessionPath) - 1] = '\0';
//                 taskEXIT_CRITICAL(&wsPathMux);

//                 // 2. Reset audio buffer
//                 xStreamBufferReset(s_streambuf_audio);
//                 wsAudioDone = false;

//                 // 3. Set bit → task_ws_audio thức, đọc path mới, connect 1 lần
//                 xEventGroupSetBits(EventGroupI2S, START_AUDIO_BIT);
//             }
//         } else {
//             ESP_LOGE(TAG, "POST /ask failed: %d", code2);
//         }
//         httpServer.end();
//     }
// }

// // ── Task: Button ───────────────────────────────────────────────────────────
// void TaskButton(void* param) {
//     pinMode(BOOT_BTN, INPUT_PULLUP);
//     bool last = true;

//     while (true) {
//         bool pressed = (digitalRead(BOOT_BTN) == LOW);

//         if (pressed && !last) {
//             if (mute_mic)
//                 Serial.println("[BTN] Busy — ignored");
//             else
//                 xEventGroupSetBits(EventGroupI2S, START_RECORD_BIT);
//         } else if (!pressed && last) {
//             xEventGroupClearBits(EventGroupI2S, START_RECORD_BIT);
//         }

//         last = pressed;
//         vTaskDelay(pdMS_TO_TICKS(20));
//     }
// }
// // ── Task: Reminder Poller ──────────────────────────────────────────────────
// void TaskReminderPoll(void* param) {
//     while (true) {
//         vTaskDelay(pdMS_TO_TICKS(1000)); // poll every 5 seconds

//         if (wsAudioActive || mute_mic) {
//             continue;
//         }

//         if (deviceKey.length() == 0) {
//             Serial.println("[REMINDER POLL] No deviceKey, skip");
//             continue;
//         }

//         HTTPClient http;

//         String url = "http://" + String(SERVER_HOST) + ":" + String(SERVER_PORT)
//                    + "/reminder/check?device_id=" + deviceKey;

//         Serial.println("[REMINDER POLL] GET:");
//         Serial.println(url);

//         http.begin(url);
//         http.setTimeout(5000);

//         int code = http.GET();

//         if (code == 200) {
//             String resp = http.getString();

//             String sessionId = parseJsonString(resp, "session_id");

//             bool hasAudio = (
//                 resp.indexOf("\"has_audio\": true") >= 0 ||
//                 resp.indexOf("\"has_audio\":true") >= 0
//             );

//             int idx = resp.indexOf("\"total_chunks\":");
//             int totalChunks = (idx >= 0) ? resp.substring(idx + 15).toInt() : 0;

//             Serial.println("[REMINDER POLL] response:");
//             Serial.println(resp);

//             Serial.printf(
//                 "[REMINDER POLL] device=%s has_audio=%d session=%s chunks=%d\n",
//                 deviceKey.c_str(),
//                 hasAudio,
//                 sessionId.c_str(),
//                 totalChunks
//             );

//             if (hasAudio && totalChunks > 0 && sessionId.length() > 0) {

//                 String newPath =
//                     "/audio/ws/" + sessionId +
//                     "?device_id=" + deviceKey;

//                 Serial.print("[REMINDER POLL] WS path: ");
//                 Serial.println(newPath);

//                 taskENTER_CRITICAL(&wsPathMux);
//                 strncpy(wsSessionPath, newPath.c_str(), sizeof(wsSessionPath) - 1);
//                 wsSessionPath[sizeof(wsSessionPath) - 1] = '\0';
//                 taskEXIT_CRITICAL(&wsPathMux);

//                 xStreamBufferReset(s_streambuf_audio);

//                 wsAudioDone = false;

//                 mute_mic = true;

//                 playBellTone();

//                 xEventGroupSetBits(EventGroupI2S, START_AUDIO_BIT);
//             }
//         } else {
//             Serial.printf("[REMINDER POLL] HTTP failed code=%d\n", code);
//         }

//         http.end();
//     }
// }
// // ── Setup ──────────────────────────────────────────────────────────────────
// void setup() {
//     Serial.begin(115200);
//     delay(1000);

//     Serial.println();
//     Serial.println("===== SETUP START =====");

//     s_mic_buf  = (uint8_t*)heap_caps_malloc(BUF_SIZE_MIC,      MALLOC_CAP_SPIRAM);
//     s_wav_buff = (uint8_t*)heap_caps_malloc(BUF_SIZE_MIC + 44, MALLOC_CAP_SPIRAM);
//     assert(s_mic_buf && s_wav_buff);

//     s_streambuf_record = xStreamBufferCreate(BUF_SIZE_MIC * 2, 1);
//     s_streambuf_audio  = xStreamBufferCreate(BUF_SIZE_AUDIO,   1);
//     assert(s_streambuf_record && s_streambuf_audio);

//     EventGroupI2S = xEventGroupCreate();
//     assert(EventGroupI2S);

//     WiFi.mode(WIFI_STA);
//     WiFi.begin(ssid, password);

//     Serial.print("[WIFI] Connecting");

//     uint32_t t = millis();

//     while (WiFi.status() != WL_CONNECTED) {
//         Serial.print(".");
//         delay(500);

//         if (millis() - t > 15000) {
//             Serial.println();
//             Serial.printf("[WIFI] FAIL status=%d\n", WiFi.status());
//             while (true) {
//                 delay(1000);
//             }
//         }
//     }

//     Serial.println();
//     Serial.println("[WIFI] OK");
//     Serial.print("[WIFI] IP: ");
//     Serial.println(WiFi.localIP());

//     Serial.println("Press q to clear device key...");

//     unsigned long startWait = millis();

//     while (millis() - startWait < 5000) {

//         if (Serial.available()) {

//             char c = Serial.read();

//             if (c == 'q' || c == 'Q') {

//                 Serial.println("[DEVICE] Releasing key on server and clearing flash...");

//                 bool ok = clearDeviceKeyFull(SERVER_HOST, SERVER_PORT);

//                 if (ok) {
//                     Serial.println("[DEVICE] Key released from server and cleared from flash");
//                     Serial.println("[DEVICE] Restarting...");

//                     delay(1000);
//                     ESP.restart();
//                 } else {
//                     Serial.println("[DEVICE] Clear failed");
//                     Serial.println("[DEVICE] Key still kept in flash to avoid server mismatch");
//                 }
//             }
//         }

//         delay(10);
//     }
//     // Lấy device_key từ server sau khi WiFi OK
//     if (!initDeviceKey(SERVER_HOST, SERVER_PORT)) {
//         Serial.println("[FATAL] Cannot init device key");
//         while (true) {
//             delay(1000);
//         }
//     }

//     setupI2S();
//     initOpusDecoder();

//     ESP_LOGI(TAG, "Free DRAM : %lu bytes", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
//     ESP_LOGI(TAG, "Free PSRAM: %lu bytes", heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

//     xTaskCreatePinnedToCore(recordTask,       "record",        4096,  NULL, 3, NULL, 1);
//     xTaskCreatePinnedToCore(TaskUpload,       "upload",        8192,  NULL, 2, NULL, 0);
//     xTaskCreatePinnedToCore(TaskButton,       "btn",           2048,  NULL, 5, NULL, 0);
//     xTaskCreatePinnedToCore(task_i2s_writer,  "i2s",           32768, NULL, 5, NULL, 1);
//     xTaskCreatePinnedToCore(task_ws_audio,    "ws",            8192,  NULL, 3, NULL, 0);
//     xTaskCreatePinnedToCore(TaskReminderPoll, "reminder_poll", 8192,  NULL, 2, NULL, 0);

//     Serial.println("===== SETUP DONE =====");
// }

// void loop() { vTaskDelay(portMAX_DELAY); }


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

// Credentials
const char* ssid       = "CISAT";
const char* password   = "09091981";
const char* groqApiKey = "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";

void setup() {
    Serial.begin(115200);

    delay(1000);

    Serial.println();
    Serial.println("===== SETUP START =====");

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

    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid, password);

    Serial.print("[WIFI] Connecting");

    uint32_t t = millis();

    while (WiFi.status() != WL_CONNECTED) {
        Serial.print(".");

        delay(500);

        if (millis() - t > 15000) {
            Serial.println();
            Serial.printf("[WIFI] FAIL status=%d\n", WiFi.status());

            while (true) {
                delay(1000);
            }
        }
    }

    Serial.println();
    Serial.println("[WIFI] OK");
    Serial.print("[WIFI] IP: ");
    Serial.println(WiFi.localIP());

    // Lấy device_key trước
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

    setupI2S();

    initOpusDecoder();

    ESP_LOGI(TAG, "Free DRAM : %lu bytes", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    ESP_LOGI(TAG, "Free PSRAM: %lu bytes", heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

    xTaskCreatePinnedToCore(recordTask,       "record",        4096,  NULL, 3, NULL, 1);
    xTaskCreatePinnedToCore(TaskUpload,       "upload",        8192,  NULL, 2, NULL, 0);
    xTaskCreatePinnedToCore(TaskButton,       "btn",           2048,  NULL, 5, NULL, 0);
    xTaskCreatePinnedToCore(task_i2s_writer,  "i2s",           32768, NULL, 5, NULL, 1);
    xTaskCreatePinnedToCore(task_ws_audio,    "ws",            8192,  NULL, 3, NULL, 0);
    xTaskCreatePinnedToCore(TaskReminderPoll, "reminder_poll", 8192,  NULL, 2, NULL, 0);

    Serial.println("===== SETUP DONE =====");
}

void loop() {
    vTaskDelay(portMAX_DELAY);
}