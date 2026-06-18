#include <Arduino.h>
#include <HTTPClient.h>
#include "esp_heap_caps.h"
#include "esp_log.h"

#include "config.h"
#include "globals.h"
#include "utils.h"
#include "device_key.h"
#include "websocket_audio.h"
#include "upload_task.h"
#include "opus_encode.h"
#include "display_text_task.h"
#include "display_task.h"

static void TaskRestoreDefaultText(void* param) {
    vTaskDelay(pdMS_TO_TICKS(20000));

    clearSetText();
    displaySetText("Sẵn sàng", "Nhấn nút để nói", "");

    vTaskDelete(NULL);
}
void TaskUpload(void* param) {
    while (true) {
        size_t n = xStreamBufferReceive(
            s_streambuf_record,
            s_wav_buff + 44,
            BUF_SIZE_MIC,
            portMAX_DELAY
        );

        if (n == 0) continue;
        SystemBusyBegin();
        // Không gọi writeWavHeader nữa vì ta gửi Opus, không gửi WAV.
        uint8_t* pcmData = s_wav_buff + 44;
        size_t pcmLen = n;

        size_t opusMaxLen = 128 * 1024;

        uint8_t* opusData = (uint8_t*)heap_caps_malloc(
            opusMaxLen,
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
        );

        if (!opusData) {
            ESP_LOGE(TAG, "malloc opusData failed");
            continue;
        }

        size_t opusLen = 0;

        bool ok = encodePcmToLengthPrefixedOpus(
            pcmData,
            pcmLen,
            opusData,
            opusMaxLen,
            &opusLen
        );

        if (!ok || opusLen == 0) {
            ESP_LOGE(TAG, "encode opus failed");
            heap_caps_free(opusData);
            continue;
        }

        String boundary = "----ESP32Boundary";

        String partHeader =
            "--" + boundary +
            "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"audio.lopus\""
            "\r\nContent-Type: application/octet-stream\r\n\r\n";

        String partFormat =
            "\r\n--" + boundary +
            "\r\nContent-Disposition: form-data; name=\"format\"\r\n\r\n"
            "length_prefixed_opus\r\n";

        String partSampleRate =
            "--" + boundary +
            "\r\nContent-Disposition: form-data; name=\"sample_rate\"\r\n\r\n" +
            String(SAMPLE_RATE_MIC) + "\r\n";

        String partChannels =
            "--" + boundary +
            "\r\nContent-Disposition: form-data; name=\"channels\"\r\n\r\n"
            "1\r\n";

        String partFrameMs =
            "--" + boundary +
            "\r\nContent-Disposition: form-data; name=\"frame_ms\"\r\n\r\n"
            "60\r\n";

        String partDevice =
            "\r\n--" + boundary +
            "\r\nContent-Disposition: form-data; name=\"device_id\"\r\n\r\n" +
            deviceKey + "\r\n";

        String partTts =
            "--" + boundary +
            "\r\nContent-Disposition: form-data; name=\"tts\"\r\n\r\n"
            "true\r\n";

        String partEnd =
            "--" + boundary + "--\r\n";

        size_t totalLen =
            partHeader.length() +
            opusLen +
            partFormat.length() +
            partSampleRate.length() +
            partChannels.length() +
            partFrameMs.length() +
            partDevice.length() +
            partTts.length() +
            partEnd.length();

        uint8_t* body = (uint8_t*)heap_caps_malloc(
            totalLen,
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
        );

        if (!body) {
            ESP_LOGE(TAG, "malloc body failed");
            heap_caps_free(opusData);
            continue;
        }

        size_t off = 0;

        memcpy(body + off, partHeader.c_str(), partHeader.length());
        off += partHeader.length();

        memcpy(body + off, opusData, opusLen);
        off += opusLen;

        memcpy(body + off, partFormat.c_str(), partFormat.length());
        off += partFormat.length();

        memcpy(body + off, partSampleRate.c_str(), partSampleRate.length());
        off += partSampleRate.length();

        memcpy(body + off, partChannels.c_str(), partChannels.length());
        off += partChannels.length();

        memcpy(body + off, partFrameMs.c_str(), partFrameMs.length());
        off += partFrameMs.length();

        memcpy(body + off, partDevice.c_str(), partDevice.length());
        off += partDevice.length();

        memcpy(body + off, partTts.c_str(), partTts.length());
        off += partTts.length();

        memcpy(body + off, partEnd.c_str(), partEnd.length());
        off += partEnd.length();

        heap_caps_free(opusData);

        HTTPClient httpServer;

        if (!WiFi.isConnected()) {
            ESP_LOGE(TAG, "WiFi lost before POST");
            heap_caps_free(body);
            SystemBusyEnd();
            continue;
        }

        httpServer.begin("http://" SERVER_HOST ":" + String(SERVER_PORT) + "/ask-audio");
        httpServer.addHeader("Content-Type", "multipart/form-data; boundary=" + boundary);
        httpServer.setTimeout(15000);

        int code2 = httpServer.POST(body, totalLen);

        heap_caps_free(body);

        if (code2 == 200) {
            String resp = httpServer.getString();

            String answer = parseJsonString(resp, "answer");
            String sessionId = parseJsonString(resp, "session_id");

            int idx = resp.indexOf("\"total_chunks\":");
            int totalChunks = idx >= 0 ? resp.substring(idx + 15).toInt() : 0;

            bool calendarLinkRequired =
                resp.indexOf("\"calendar_link_required\":true") >= 0;

            String displayLine1 = parseJsonString(resp, "display_line1");
            String displayLine2 = parseJsonString(resp, "display_line2");
            String displayLine3 = parseJsonString(resp, "display_line3");

            if (calendarLinkRequired) {
                if (displayLine1.length() == 0) displayLine1 = "Liên kết Gmail";
                if (displayLine2.length() == 0) displayLine2 = "Device Key:";
                if (displayLine3.length() == 0) displayLine3 = deviceKey;

                setText(
                    displayLine1.c_str(),
                    displayLine2.c_str(),
                    displayLine3.c_str()
                );

                xTaskCreatePinnedToCore(
                    TaskRestoreDefaultText,
                    "restore_text",
                    4096,
                    NULL,
                    1,
                    NULL,
                    1
                );

                Serial.println("[CALENDAR LINK] Required");
                Serial.print("[CALENDAR LINK] Device Key: ");
                Serial.println(displayLine3);
                
            }

            Serial.printf(
                "[UPLOAD AUDIO] session=%s chunks=%d\n",
                sessionId.c_str(),
                totalChunks
            );

            Serial.printf("[UPLOAD AUDIO] answer=%s\n", answer.c_str());

            if (totalChunks > 0 && sessionId.length() > 0) {
                if (!calendarLinkRequired) {
                    displayTextPrepareStreaming(answer.c_str());
                }

                String newPath =
                    "/audio/ws/" + sessionId +
                    "?device_id=" + deviceKey;

                setWsSessionPath(newPath);

                xStreamBufferReset(s_streambuf_audio);

                wsAudioDone = false;
                xEventGroupSetBits(EventGroupI2S, START_AUDIO_BIT);
            }
        } else {
            ESP_LOGE(TAG, "POST /ask-audio failed: %d", code2);
            Serial.println(httpServer.getString());
        }

        httpServer.end();
        SystemBusyEnd();
    }
}