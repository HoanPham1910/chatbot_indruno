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

// =====================================================
// CONFIG
// =====================================================
#define UPLOAD_HTTP_TIMEOUT_MS     20000
#define UPLOAD_RESPONSE_WAIT_MS    100

// =====================================================
// RESTORE DEFAULT DISPLAY
// =====================================================
static void TaskRestoreDefaultText(void* param)
{
    vTaskDelay(pdMS_TO_TICKS(20000));

    clearSetText();

    displaySetText(
        "Sẵn sàng",
        "Nhấn nút để nói",
        ""
    );

    vTaskDelete(NULL);
}

// =====================================================
// RESET AUDIO RESPONSE STATE
//
// Gọi trước MỖI request mới.
// Session trước không được ảnh hưởng session sau.
// =====================================================
static void resetAudioResponseState()
{
    // WS session cũ coi như đã kết thúc
    wsAudioDone = true;

    // Xóa compressed audio còn dư
    if (s_streambuf_audio != NULL)
    {
        xStreamBufferReset(
            s_streambuf_audio
        );
    }

    // Xóa path session cũ
    setWsSessionPath("");

    Serial.println(
        "[UPLOAD] Previous audio state cleared"
    );
}

// =====================================================
// CHECK RESPONSE
// =====================================================
static bool isValidAudioResponse(
    const String& resp,
    const String& sessionId,
    int totalChunks
)
{
    if (resp.length() == 0)
    {
        Serial.println(
            "[UPLOAD] ERROR: HTTP 200 but response body is EMPTY"
        );

        return false;
    }

    if (sessionId.length() == 0)
    {
        Serial.println(
            "[UPLOAD] ERROR: session_id missing"
        );

        return false;
    }

    if (totalChunks <= 0)
    {
        Serial.printf(
            "[UPLOAD] ERROR: invalid total_chunks=%d\n",
            totalChunks
        );

        return false;
    }

    return true;
}

// =====================================================
// UPLOAD TASK
// =====================================================
void TaskUpload(void* param)
{
    while (true)
    {
        // =================================================
        // WAIT RECORDED PCM
        // =================================================
        size_t n =
            xStreamBufferReceive(
                s_streambuf_record,
                s_wav_buff + 44,
                BUF_SIZE_MIC,
                portMAX_DELAY
            );

        if (n == 0)
        {
            continue;
        }

        Serial.printf(
            "[UPLOAD] Received PCM: %u bytes\n",
            (unsigned)n
        );

        SystemBusyBegin();

        // =================================================
        // RESET STATE FROM PREVIOUS REQUEST
        // =================================================
        resetAudioResponseState();

        // =================================================
        // PCM
        // =================================================
        uint8_t* pcmData =
            s_wav_buff + 44;

        size_t pcmLen = n;

        // =================================================
        // OPUS BUFFER
        // =================================================
        const size_t opusMaxLen =
            128 * 1024;

        uint8_t* opusData =
            (uint8_t*)heap_caps_malloc(
                opusMaxLen,
                MALLOC_CAP_SPIRAM |
                MALLOC_CAP_8BIT
            );

        if (!opusData)
        {
            ESP_LOGE(
                TAG,
                "malloc opusData failed"
            );

            SystemBusyEnd();

            continue;
        }

        // =================================================
        // ENCODE OPUS
        // =================================================
        size_t opusLen = 0;

        bool encodeOk =
            encodePcmToLengthPrefixedOpus(
                pcmData,
                pcmLen,
                opusData,
                opusMaxLen,
                &opusLen
            );

        if (
            !encodeOk ||
            opusLen == 0
        )
        {
            ESP_LOGE(
                TAG,
                "encode opus failed"
            );

            heap_caps_free(
                opusData
            );

            SystemBusyEnd();

            continue;
        }

        Serial.printf(
            "[UPLOAD] OPUS encoded: %u bytes\n",
            (unsigned)opusLen
        );

        // =================================================
        // MULTIPART
        // =================================================
        String boundary =
            "----ESP32Boundary";

        String CRLF = "\r\n";
        String DASH = "--";

        // =================================================
        // FILE
        // =================================================
        String partHeader =
            DASH +
            boundary +
            CRLF +

            "Content-Disposition: form-data; "
            "name=\"file\"; "
            "filename=\"audio.lopus\"" +
            CRLF +

            "Content-Type: application/octet-stream" +
            CRLF +
            CRLF;

        // =================================================
        // FORMAT
        // =================================================
        String partFormat =
            CRLF +
            DASH +
            boundary +
            CRLF +

            "Content-Disposition: form-data; "
            "name=\"format\"" +
            CRLF +
            CRLF +

            "length_prefixed_opus" +
            CRLF;

        // =================================================
        // SAMPLE RATE
        // =================================================
        String partSampleRate =
            DASH +
            boundary +
            CRLF +

            "Content-Disposition: form-data; "
            "name=\"sample_rate\"" +
            CRLF +
            CRLF +

            String(SAMPLE_RATE_MIC) +
            CRLF;

        // =================================================
        // CHANNELS
        // =================================================
        String partChannels =
            DASH +
            boundary +
            CRLF +

            "Content-Disposition: form-data; "
            "name=\"channels\"" +
            CRLF +
            CRLF +

            "1" +
            CRLF;

        // =================================================
        // FRAME MS
        // =================================================
        String partFrameMs =
            DASH +
            boundary +
            CRLF +

            "Content-Disposition: form-data; "
            "name=\"frame_ms\"" +
            CRLF +
            CRLF +

            "60" +
            CRLF;

        // =================================================
        // DEVICE ID
        // =================================================
        String partDevice =
            DASH +
            boundary +
            CRLF +

            "Content-Disposition: form-data; "
            "name=\"device_id\"" +
            CRLF +
            CRLF +

            deviceKey +
            CRLF;

        // =================================================
        // TTS
        // =================================================
        String partTts =
            DASH +
            boundary +
            CRLF +

            "Content-Disposition: form-data; "
            "name=\"tts\"" +
            CRLF +
            CRLF +

            "true" +
            CRLF;

        // =================================================
        // END
        // =================================================
        String partEnd =
            DASH +
            boundary +
            DASH +
            CRLF;

        // =================================================
        // CALCULATE TOTAL LENGTH
        // =================================================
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

        // =================================================
        // CREATE HTTP BODY
        // =================================================
        uint8_t* body =
            (uint8_t*)heap_caps_malloc(
                totalLen,
                MALLOC_CAP_SPIRAM |
                MALLOC_CAP_8BIT
            );

        if (!body)
        {
            ESP_LOGE(
                TAG,
                "malloc body failed"
            );

            heap_caps_free(
                opusData
            );

            SystemBusyEnd();

            continue;
        }

        size_t off = 0;

        // =================================================
        // COPY MULTIPART DATA
        // =================================================
        memcpy(
            body + off,
            partHeader.c_str(),
            partHeader.length()
        );

        off +=
            partHeader.length();

        memcpy(
            body + off,
            opusData,
            opusLen
        );

        off +=
            opusLen;

        memcpy(
            body + off,
            partFormat.c_str(),
            partFormat.length()
        );

        off +=
            partFormat.length();

        memcpy(
            body + off,
            partSampleRate.c_str(),
            partSampleRate.length()
        );

        off +=
            partSampleRate.length();

        memcpy(
            body + off,
            partChannels.c_str(),
            partChannels.length()
        );

        off +=
            partChannels.length();

        memcpy(
            body + off,
            partFrameMs.c_str(),
            partFrameMs.length()
        );

        off +=
            partFrameMs.length();

        memcpy(
            body + off,
            partDevice.c_str(),
            partDevice.length()
        );

        off +=
            partDevice.length();

        memcpy(
            body + off,
            partTts.c_str(),
            partTts.length()
        );

        off +=
            partTts.length();

        memcpy(
            body + off,
            partEnd.c_str(),
            partEnd.length()
        );

        off +=
            partEnd.length();

        // OPUS đã copy vào body
        heap_caps_free(
            opusData
        );

        // =================================================
        // VERIFY MULTIPART SIZE
        // =================================================
        if (off != totalLen)
        {
            Serial.printf(
                "[UPLOAD] FATAL multipart size mismatch "
                "off=%u total=%u\n",
                (unsigned)off,
                (unsigned)totalLen
            );

            heap_caps_free(
                body
            );

            SystemBusyEnd();

            continue;
        }

        // =================================================
        // WIFI CHECK
        // =================================================
        if (!WiFi.isConnected())
        {
            ESP_LOGE(
                TAG,
                "WiFi lost before POST"
            );

            heap_caps_free(
                body
            );

            SystemBusyEnd();

            continue;
        }

        // =================================================
        // MEMORY LOG
        // =================================================
        ESP_LOGI(
            TAG,
            "PRE-POST heap DRAM=%lu PSRAM=%lu",
            heap_caps_get_free_size(
                MALLOC_CAP_INTERNAL
            ),
            heap_caps_get_free_size(
                MALLOC_CAP_SPIRAM
            )
        );

        ESP_LOGI(
            TAG,
            "totalLen=%u opusLen=%u",
            (unsigned)totalLen,
            (unsigned)opusLen
        );

        // =================================================
        // URL
        // =================================================
        String url =
            "http://" +
            String(SERVER_HOST) +
            ":" +
            String(SERVER_PORT) +
            "/ask-audio";

        ESP_LOGI(
            TAG,
            "Posting to %s",
            url.c_str()
        );

        // =================================================
        // HTTP
        // =================================================
        HTTPClient httpServer;

        // QUAN TRỌNG:
        // Không reuse connection từ request trước.
        httpServer.setReuse(false);

        httpServer.setTimeout(
            UPLOAD_HTTP_TIMEOUT_MS
        );

        bool beginOk =
            httpServer.begin(url);

        if (!beginOk)
        {
            ESP_LOGE(
                TAG,
                "HTTP begin failed"
            );

            heap_caps_free(
                body
            );

            SystemBusyEnd();

            continue;
        }

        httpServer.addHeader(
            "Content-Type",
            "multipart/form-data; boundary=" +
            boundary
        );

        // Ép server đóng connection sau response.
        // Tránh stale keep-alive ở request thứ 2.
        httpServer.addHeader(
            "Connection",
            "close"
        );

        // =================================================
        // POST
        // =================================================
        int code2 =
            httpServer.POST(
                body,
                totalLen
            );

        ESP_LOGI(
            TAG,
            "POST returned: %d",
            code2
        );

        // =================================================
        // IMPORTANT:
        // Chưa free body trước khi xử lý HTTP hoàn tất.
        // =================================================

        if (code2 < 0)
        {
            ESP_LOGE(
                TAG,
                "HTTP error: %s",
                httpServer
                    .errorToString(code2)
                    .c_str()
            );

            httpServer.end();

            heap_caps_free(
                body
            );

            SystemBusyEnd();

            continue;
        }

        // =================================================
        // RESPONSE INFO
        // =================================================
        int responseSize =
            httpServer.getSize();

        Serial.printf(
            "[UPLOAD] HTTP code=%d contentLength=%d\n",
            code2,
            responseSize
        );

        // Cho TCP task một chút thời gian.
        vTaskDelay(
            pdMS_TO_TICKS(
                UPLOAD_RESPONSE_WAIT_MS
            )
        );

        // =================================================
        // READ RESPONSE
        // =================================================
        String resp =
            httpServer.getString();

        Serial.printf(
            "[UPLOAD] Response length=%u\n",
            (unsigned)resp.length()
        );

        // CỰC KỲ QUAN TRỌNG để debug lần 2.
        Serial.println(
            "========== RAW RESPONSE =========="
        );

        Serial.println(resp);

        Serial.println(
            "=================================="
        );

        // HTTP session đã xử lý xong
        httpServer.end();

        // Bây giờ mới free request body
        heap_caps_free(
            body
        );

        // =================================================
        // HTTP STATUS CHECK
        // =================================================
        if (code2 != 200)
        {
            ESP_LOGE(
                TAG,
                "POST /ask-audio failed: %d",
                code2
            );

            SystemBusyEnd();

            continue;
        }

        // =================================================
        // EMPTY HTTP BODY
        // =================================================
        if (resp.length() == 0)
        {
            Serial.println(
                "[UPLOAD] ERROR: HTTP 200 with EMPTY body"
            );

            Serial.println(
                "[UPLOAD] No WebSocket will be started"
            );

            SystemBusyEnd();

            continue;
        }

        // =================================================
        // PARSE RESPONSE
        // =================================================
        String answer =
            parseJsonString(
                resp,
                "answer"
            );

        String sessionId =
            parseJsonString(
                resp,
                "session_id"
            );

        // =================================================
        // TOTAL CHUNKS
        // =================================================
        int totalChunks = 0;

        int idx =
            resp.indexOf(
                "\"total_chunks\":"
            );

        if (idx >= 0)
        {
            totalChunks =
                resp
                    .substring(
                        idx + 15
                    )
                    .toInt();
        }

        // =================================================
        // CALENDAR
        // =================================================
        bool calendarLinkRequired =
            resp.indexOf(
                "\"calendar_link_required\":true"
            ) >= 0;

        String displayLine1 =
            parseJsonString(
                resp,
                "display_line1"
            );

        String displayLine2 =
            parseJsonString(
                resp,
                "display_line2"
            );

        String displayLine3 =
            parseJsonString(
                resp,
                "display_line3"
            );

        // =================================================
        // DEBUG PARSED DATA
        // =================================================
        Serial.printf(
            "[UPLOAD AUDIO] session=%s chunks=%d\n",
            sessionId.c_str(),
            totalChunks
        );

        Serial.printf(
            "[UPLOAD AUDIO] answer length=%u\n",
            (unsigned)answer.length()
        );

        Serial.printf(
            "[UPLOAD AUDIO] answer=%s\n",
            answer.c_str()
        );

        // =================================================
        // CALENDAR LINK DISPLAY
        // =================================================
        if (calendarLinkRequired)
        {
            if (
                displayLine1.length() == 0
            )
            {
                displayLine1 =
                    "Liên kết Gmail";
            }

            if (
                displayLine2.length() == 0
            )
            {
                displayLine2 =
                    "Device Key:";
            }

            if (
                displayLine3.length() == 0
            )
            {
                displayLine3 =
                    deviceKey;
            }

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

            Serial.println(
                "[CALENDAR LINK] Required"
            );

            Serial.printf(
                "[CALENDAR LINK] Device Key: %s\n",
                displayLine3.c_str()
            );
        }

        // =================================================
        // VALIDATE AUDIO SESSION
        // =================================================
        if (
            !isValidAudioResponse(
                resp,
                sessionId,
                totalChunks
            )
        )
        {
            Serial.println(
                "[UPLOAD] Response has no playable audio"
            );

            SystemBusyEnd();

            continue;
        }

        // =================================================
        // PREPARE DISPLAY TEXT
        // =================================================
        if (!calendarLinkRequired)
        {
            displayTextPrepareStreaming(
                answer.c_str()
            );
        }

        // =================================================
        // BUILD WS PATH
        // =================================================
        String newPath =
            "/audio/ws/" +
            sessionId +
            "?device_id=" +
            deviceKey;

        Serial.printf(
            "[UPLOAD] WS path=%s\n",
            newPath.c_str()
        );

        // =================================================
        // START NEW AUDIO SESSION
        // =================================================

        // Path trước
        setWsSessionPath(
            newPath
        );

        // Buffer phải sạch trước WS mới.
        xStreamBufferReset(
            s_streambuf_audio
        );

        // Quan trọng:
        // session mới bắt đầu.
        wsAudioDone = false;

        // Memory barrier nhỏ về scheduling:
        taskYIELD();

        // Wake WebSocket task.
        xEventGroupSetBits(
            EventGroupI2S,
            START_AUDIO_BIT
        );

        Serial.println(
            "[UPLOAD] START_AUDIO_BIT sent"
        );

        SystemBusyEnd();
    }
}