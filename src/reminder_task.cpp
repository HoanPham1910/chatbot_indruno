#include <Arduino.h>
#include <HTTPClient.h>

#include "config.h"
#include "globals.h"
#include "utils.h"
#include "device_key.h"
#include "audio_i2s.h"
#include "websocket_audio.h"
#include "reminder_task.h"


//  * File khai báo task kiểm tra lịch nhắc từ server.
void TaskReminderPoll(void* param) {
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(5000));

        if (wsAudioActive || mute_mic) {
            continue;
        }

        if (deviceKey.length() == 0) {
            Serial.println("[REMINDER POLL] No deviceKey, skip");
            continue;
        }

        HTTPClient http;

        String url =
            "http://" + String(SERVER_HOST) + ":" + String(SERVER_PORT) +
            "/reminder/check?device_id=" + deviceKey;

        Serial.println("[REMINDER POLL] GET:");
        Serial.println(url);

        http.begin(url);
        http.setTimeout(5000);

        int code = http.GET();

        if (code == 200) {
            String resp = http.getString();

            String sessionId = parseJsonString(resp, "session_id");

            bool hasAudio =
                resp.indexOf("\"has_audio\": true") >= 0 ||
                resp.indexOf("\"has_audio\":true") >= 0;

            int idx = resp.indexOf("\"total_chunks\":");
            int totalChunks = idx >= 0 ? resp.substring(idx + 15).toInt() : 0;

            Serial.println("[REMINDER POLL] response:");
            Serial.println(resp);

            Serial.printf(
                "[REMINDER POLL] device=%s has_audio=%d session=%s chunks=%d\n",
                deviceKey.c_str(),
                hasAudio,
                sessionId.c_str(),
                totalChunks
            );

            if (hasAudio && totalChunks > 0 && sessionId.length() > 0) {
                String newPath =
                    "/audio/ws/" + sessionId +
                    "?device_id=" + deviceKey;

                Serial.print("[REMINDER POLL] WS path: ");
                Serial.println(newPath);

                setWsSessionPath(newPath);

                xStreamBufferReset(s_streambuf_audio);

                wsAudioDone = false;

                mute_mic = true;

                playBellTone();

                xEventGroupSetBits(EventGroupI2S, START_AUDIO_BIT);
            }
        } else {
            Serial.printf("[REMINDER POLL] HTTP failed code=%d\n", code);
        }

        http.end();
    }
}