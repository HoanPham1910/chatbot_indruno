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

void TaskUpload(void* param) {
    while (true) {
        size_t n = xStreamBufferReceive(
            s_streambuf_record,
            s_wav_buff + 44,
            BUF_SIZE_MIC,
            portMAX_DELAY
        );

        if (n == 0) continue;

        writeWavHeader(s_wav_buff, n);

        size_t wavSize = n + 44;

        String boundary = "----ESP32Boundary";

        String partHeader =
            "--" + boundary +
            "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"audio.wav\""
            "\r\nContent-Type: audio/wav\r\n\r\n";

        String partModel =
            "\r\n--" + boundary +
            "\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\n"
            "whisper-large-v3-turbo\r\n";

        String partLang =
            "--" + boundary +
            "\r\nContent-Disposition: form-data; name=\"language\"\r\n\r\n"
            "vi\r\n";

        String partEnd =
            "--" + boundary + "--\r\n";

        size_t totalLen =
            partHeader.length() +
            wavSize +
            partModel.length() +
            partLang.length() +
            partEnd.length();

        uint8_t* body = (uint8_t*)heap_caps_malloc(totalLen, MALLOC_CAP_SPIRAM);

        if (!body) {
            ESP_LOGE(TAG, "malloc body failed");
            continue;
        }

        size_t off = 0;

        memcpy(body + off, partHeader.c_str(), partHeader.length());
        off += partHeader.length();

        memcpy(body + off, s_wav_buff, wavSize);
        off += wavSize;

        memcpy(body + off, partModel.c_str(), partModel.length());
        off += partModel.length();

        memcpy(body + off, partLang.c_str(), partLang.length());
        off += partLang.length();

        memcpy(body + off, partEnd.c_str(), partEnd.length());

        HTTPClient httpGroq;

        httpGroq.begin("https://api.groq.com/openai/v1/audio/transcriptions");
        httpGroq.addHeader("Authorization", String("Bearer ") + groqApiKey);
        httpGroq.addHeader("Content-Type", "multipart/form-data; boundary=" + boundary);
        httpGroq.setTimeout(15000);

        String transcript = "";

        int code = httpGroq.POST(body, totalLen);

        heap_caps_free(body);

        if (code == 200) {
            String resp = httpGroq.getString();

            transcript = parseJsonString(resp, "text");

            Serial.println("[STT] " + transcript);
        } else {
            ESP_LOGE(TAG, "Groq error: %d", code);
        }

        httpGroq.end();

        if (transcript.length() == 0) continue;

        transcript.replace("\"", "\\\"");

        String jsonBody =
            "{\"question\":\"" + transcript +
            "\",\"device_id\":\"" + deviceKey + "\"}";

        HTTPClient httpServer;

        httpServer.begin("http://" SERVER_HOST ":" + String(SERVER_PORT) + "/ask");
        httpServer.addHeader("Content-Type", "application/json");
        httpServer.setTimeout(30000);

        int code2 = httpServer.POST(jsonBody);

        if (code2 == 200) {
            String resp = httpServer.getString();

            String sessionId = parseJsonString(resp, "session_id");

            int idx = resp.indexOf("\"total_chunks\":");
            int totalChunks = idx >= 0 ? resp.substring(idx + 15).toInt() : 0;

            Serial.printf(
                "[UPLOAD] session=%s chunks=%d\n",
                sessionId.c_str(),
                totalChunks
            );

            if (totalChunks > 0 && sessionId.length() > 0) {
                String newPath =
                    "/audio/ws/" + sessionId +
                    "?device_id=" + deviceKey;

                setWsSessionPath(newPath);

                xStreamBufferReset(s_streambuf_audio);

                wsAudioDone = false;

                xEventGroupSetBits(EventGroupI2S, START_AUDIO_BIT);
            }
        } else {
            ESP_LOGE(TAG, "POST /ask failed: %d", code2);
        }

        httpServer.end();
    }
}