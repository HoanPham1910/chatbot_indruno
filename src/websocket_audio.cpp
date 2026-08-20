#include <Arduino.h>
#include <string.h>

#include "config.h"
#include "globals.h"
#include "websocket_audio.h"
#include "display_text_task.h"

// =====================================================
// CONFIG
// =====================================================

// Chỉ timeout khi chờ chunk đầu tiên.
// KHÔNG giới hạn tổng thời gian audio.
#define WS_FIRST_DATA_TIMEOUT_MS  15000

// Sau khi đã nhận audio:
// nếu server không gửi thêm data trong 15 giây thì coi là stall.
#define WS_STALL_TIMEOUT_MS       15000

static int wsAudioChunkIndex = 0;

// =====================================================
// SESSION PATH
// =====================================================
void setWsSessionPath(const String& path)
{
    taskENTER_CRITICAL(&wsPathMux);

    strncpy(
        wsSessionPath,
        path.c_str(),
        sizeof(wsSessionPath) - 1
    );

    wsSessionPath[
        sizeof(wsSessionPath) - 1
    ] = '\0';

    taskEXIT_CRITICAL(&wsPathMux);
}

// =====================================================
// WS EVENT CALLBACK
// =====================================================
static void onWsAudioEvent(
    WStype_t type,
    uint8_t* payload,
    size_t length
)
{
    switch (type)
    {
        // =================================================
        // CONNECTED
        // =================================================
        case WStype_CONNECTED:
        {
            Serial.println(
                "[WS] Connected"
            );

            wsAudioChunkIndex = 0;

            break;
        }

        // =================================================
        // BINARY AUDIO DATA
        // =================================================
        case WStype_BIN:
        {
            if (
                payload == nullptr ||
                length == 0
            )
            {
                break;
            }

            size_t totalSent = 0;

            // =============================================
            // Đưa toàn bộ binary WS vào StreamBuffer.
            //
            // Nếu StreamBuffer đầy:
            // đợi I2S consume rồi tiếp tục.
            //
            // TUYỆT ĐỐI không bỏ chunk.
            // =============================================
            while (totalSent < length)
            {
                size_t sent =
                    xStreamBufferSend(
                        s_streambuf_audio,
                        payload + totalSent,
                        length - totalSent,
                        pdMS_TO_TICKS(200)
                    );

                if (sent > 0)
                {
                    totalSent += sent;
                }
                else
                {
                    vTaskDelay(
                        pdMS_TO_TICKS(5)
                    );
                }
            }

            wsAudioChunkIndex++;

            break;
        }

        // =================================================
        // DISCONNECTED
        // =================================================
        case WStype_DISCONNECTED:
        {
            Serial.println(
                "[WS] Disconnected - no more network data"
            );

            // =============================================
            // QUAN TRỌNG
            //
            // WS disconnect chỉ có nghĩa:
            // SERVER KHÔNG GỬI THÊM DATA.
            //
            // Không có nghĩa loa đã phát xong.
            //
            // task_i2s_writer sẽ tiếp tục:
            //
            // StreamBuffer
            //      ↓
            // Opus decode
            //      ↓
            // I2S
            //      ↓
            // buffer hết
            //      ↓
            // drain
            // =============================================
            wsAudioDone = true;

            break;
        }

        // =================================================
        // ERROR
        // =================================================
        case WStype_ERROR:
        {
            Serial.println(
                "[WS] Error"
            );

            wsAudioDone = true;

            break;
        }

        default:
        {
            break;
        }
    }
}

// =====================================================
// WS AUDIO TASK
// =====================================================
void task_ws_audio(void* param)
{
    // =================================================
    // REGISTER CALLBACK ONCE
    // =================================================
    wsAudio.onEvent(
        onWsAudioEvent
    );

    // Không tự reconnect.
    wsAudio.setReconnectInterval(0);

    // Không dùng heartbeat của WebSocket library.
    wsAudio.enableHeartbeat(
        0,
        0,
        0
    );

    // =================================================
    // MAIN TASK LOOP
    // =================================================
    while (true)
    {
        // =================================================
        // WAIT FOR NEW AUDIO SESSION
        // =================================================
        xEventGroupWaitBits(
            EventGroupI2S,
            START_AUDIO_BIT,

            // clear bit khi nhận
            pdTRUE,

            // wait all bits
            pdTRUE,

            portMAX_DELAY
        );

        // =================================================
        // GET SESSION PATH
        // =================================================
        char path[128];

        taskENTER_CRITICAL(
            &wsPathMux
        );

        strncpy(
            path,
            wsSessionPath,
            sizeof(path) - 1
        );

        path[
            sizeof(path) - 1
        ] = '\0';

        taskEXIT_CRITICAL(
            &wsPathMux
        );

        // =================================================
        // VALIDATE PATH
        // =================================================
        if (path[0] == '\0')
        {
            Serial.println(
                "[WS] Empty session path - skip"
            );

            continue;
        }

        Serial.printf(
            "[WS] Connecting -> %s\n",
            path
        );

        // =================================================
        // RESET SESSION STATE
        // =================================================
        wsAudioDone = false;

        wsAudioActive = true;

        wsAudioChunkIndex = 0;

        // Audio của session cũ phải sạch.
        xStreamBufferReset(
            s_streambuf_audio
        );

        SystemBusyBegin();

        // =================================================
        // CLEAN PREVIOUS CONNECTION
        // =================================================
        wsAudio.disconnect();

        vTaskDelay(
            pdMS_TO_TICKS(50)
        );

        // =================================================
        // START NEW WEBSOCKET
        // =================================================
        wsAudio.begin(
            SERVER_HOST,
            SERVER_PORT,
            path
        );

        // =================================================
        // SESSION TIMERS
        // =================================================

        // Chỉ dùng để timeout lúc CHƯA có chunk đầu.
        uint32_t connectStartMs =
            millis();

        // Cập nhật mỗi khi chunk count thay đổi.
        uint32_t lastDataMs =
            connectStartMs;

        int lastChunkCnt = 0;

        // Dùng để giảm log spam.
        int lastLoggedChunkCnt = -1;

        // =================================================
        // WEBSOCKET LOOP
        // =================================================
        while (!wsAudioDone)
        {
            // =============================================
            // Process WebSocket
            // =============================================
            wsAudio.loop();

            int curChunks =
                wsAudioChunkIndex;

            // =============================================
            // NEW DATA RECEIVED
            // =============================================
            if (
                curChunks !=
                lastChunkCnt
            )
            {
                lastDataMs =
                    millis();

                lastChunkCnt =
                    curChunks;
            }

            // =============================================
            // DEBUG CHUNK
            // =============================================
            if (
                curChunks > 0 &&
                curChunks !=
                    lastLoggedChunkCnt
            )
            {
                lastLoggedChunkCnt =
                    curChunks;

                Serial.printf(
                    "[WS] RX chunks=%d buffered=%u\n",
                    curChunks,
                    (unsigned)
                    xStreamBufferBytesAvailable(
                        s_streambuf_audio
                    )
                );
            }

            uint32_t now =
                millis();

            // =================================================
            // TIMEOUT #1
            //
            // Chưa nhận được audio nào.
            //
            // Ví dụ:
            // WS connect thành công nhưng server không gửi data.
            // =================================================
            if (
                curChunks == 0 &&
                (uint32_t)(
                    now -
                    connectStartMs
                ) >
                WS_FIRST_DATA_TIMEOUT_MS
            )
            {
                Serial.println(
                    "[WS] Timeout waiting for first audio chunk"
                );

                wsAudioDone = true;

                break;
            }

            // =================================================
            // TIMEOUT #2
            //
            // ĐÃ nhận audio.
            //
            // KHÔNG giới hạn tổng session.
            //
            // Audio có thể:
            // 10 giây
            // 30 giây
            // 60 giây
            // 2 phút
            //
            // đều được.
            //
            // Chỉ kill WS nếu server không gửi thêm
            // chunk nào trong 15 giây.
            // =================================================
            if (
                curChunks > 0 &&
                (uint32_t)(
                    now -
                    lastDataMs
                ) >
                WS_STALL_TIMEOUT_MS
            )
            {
                Serial.printf(
                    "[WS] Stall timeout "
                    "(chunks=%d, idle=%u ms, buffered=%u)\n",

                    curChunks,

                    (unsigned)(
                        now -
                        lastDataMs
                    ),

                    (unsigned)
                    xStreamBufferBytesAvailable(
                        s_streambuf_audio
                    )
                );

                wsAudioDone = true;

                break;
            }

            // =================================================
            // GIVE CPU TO OTHER TASKS
            // =================================================
            vTaskDelay(
                pdMS_TO_TICKS(1)
            );
        }

        // =================================================
        // NETWORK SESSION FINISHED
        // =================================================

        // Đóng socket.
        wsAudio.disconnect();

        vTaskDelay(
            pdMS_TO_TICKS(20)
        );

        // =================================================
        // QUAN TRỌNG:
        //
        // false ở đây CHỈ nghĩa là:
        // WebSocket không còn hoạt động.
        //
        // StreamBuffer có thể vẫn còn rất nhiều audio.
        //
        // task_i2s_writer vẫn phải tiếp tục phát.
        // =================================================
        wsAudioActive = false;

        SystemBusyEnd();

        // =================================================
        // FINAL DEBUG
        // =================================================
        Serial.printf(
            "[WS] Network done "
            "(chunks=%d, buffered=%u)\n",

            wsAudioChunkIndex,

            (unsigned)
            xStreamBufferBytesAvailable(
                s_streambuf_audio
            )
        );
    }
}