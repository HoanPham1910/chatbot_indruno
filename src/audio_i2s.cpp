#include <Arduino.h>
#include <math.h>

#include "driver/i2s.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "opus.h"

#include "config.h"
#include "globals.h"
#include "audio_i2s.h"
#include "voice_player.h"
#include "display_task.h"
#include "display_text_task.h"


static void waitI2sPlaybackDrain(size_t lastWrittenBytes)
{
    // 16-bit mono:
    // 2 bytes = 1 sample
    const uint32_t bytesPerSecond =
        SAMPLE_RATE_AUDIO * sizeof(int16_t);

    uint32_t audioMs =
        (uint32_t)(
            ((uint64_t)lastWrittenBytes * 1000ULL)
            / bytesPerSecond
        );

    // DMA của bạn:
    // dma_buf_count = 8
    // dma_buf_len   = 1024 samples
    //
    // Worst case toàn bộ DMA đang chứa audio:
    uint32_t dmaMs =
        (uint32_t)(
            ((uint64_t)8 * 1024 * 1000ULL)
            / SAMPLE_RATE_AUDIO
        );

    // Không cần chờ toàn bộ dmaMs trong đa số trường hợp,
    // nhưng cộng margin để tránh cắt đuôi audio.
    uint32_t waitMs = audioMs + 150;

    // Giới hạn hợp lý
    if (waitMs < 100)
        waitMs = 100;

    if (waitMs > dmaMs + 200)
        waitMs = dmaMs + 200;

    Serial.printf(
        "[I2S] Drain wait: %u ms\n",
        waitMs
    );

    vTaskDelay(pdMS_TO_TICKS(waitMs));
}
// =====================================================
// OPUS DECODER
// =====================================================
void initOpusDecoder()
{
    int err;

    s_opus_dec = opus_decoder_create(
        OPUS_SAMPLE_RATE,
        OPUS_CHANNELS,
        &err
    );

    if (err != OPUS_OK || !s_opus_dec)
    {
        Serial.printf(
            "[OPUS] Create failed: %d\n",
            err
        );
    }
    else
    {
        Serial.println("[OPUS] Decoder OK");
    }
}

// =====================================================
// I2S SETUP
// =====================================================
void setupI2S()
{
    // =================================================
    // MICROPHONE
    // =================================================
    i2s_config_t config_mic =
    {
        .mode = (i2s_mode_t)(
            I2S_MODE_MASTER |
            I2S_MODE_RX
        ),

        .sample_rate = SAMPLE_RATE_MIC,

        .bits_per_sample =
            I2S_BITS_PER_SAMPLE_16BIT,

        .channel_format =
            I2S_CHANNEL_FMT_ONLY_LEFT,

        .communication_format =
            I2S_COMM_FORMAT_STAND_I2S,

        .intr_alloc_flags = 0,

        .dma_buf_count = 16,

        .dma_buf_len = 1024,

        .use_apll = false,

        .tx_desc_auto_clear = false,
    };

    esp_err_t err = i2s_driver_install(
        I2S_NUM_MIC,
        &config_mic,
        0,
        NULL
    );

    Serial.printf(
        "[I2S] MIC driver_install: %s (%d)\n",
        esp_err_to_name(err),
        err
    );

    i2s_pin_config_t pins_mic =
    {
        .bck_io_num = I2S_SCK_MIC,
        .ws_io_num = I2S_WS_MIC,
        .data_out_num = I2S_PIN_NO_CHANGE,
        .data_in_num = I2S_SD_MIC,
    };

    err = i2s_set_pin(
        I2S_NUM_MIC,
        &pins_mic
    );

    Serial.printf(
        "[I2S] MIC set_pin: %s (%d)\n",
        esp_err_to_name(err),
        err
    );

    // =================================================
    // SPEAKER
    // =================================================
    i2s_config_t config_audio =
    {
        .mode = (i2s_mode_t)(
            I2S_MODE_MASTER |
            I2S_MODE_TX
        ),

        .sample_rate = SAMPLE_RATE_AUDIO,

        .bits_per_sample =
            I2S_BITS_PER_SAMPLE_16BIT,

        .channel_format =
            I2S_CHANNEL_FMT_ONLY_LEFT,

        .communication_format =
            I2S_COMM_FORMAT_STAND_I2S,

        .intr_alloc_flags =
            ESP_INTR_FLAG_LEVEL1,

        .dma_buf_count = 8,

        .dma_buf_len = 1024,

        .use_apll = false,

        .tx_desc_auto_clear = true,
    };

    err = i2s_driver_install(
        I2S_NUM_AUDIO,
        &config_audio,
        0,
        NULL
    );

    Serial.printf(
        "[I2S] AUDIO driver_install: %s (%d)\n",
        esp_err_to_name(err),
        err
    );

    i2s_pin_config_t pins_audio =
    {
        .mck_io_num = I2S_PIN_NO_CHANGE,
        .bck_io_num = I2S_BCLK_AUDIO,
        .ws_io_num = I2S_LRC_AUDIO,
        .data_out_num = I2S_DOUT_AUDIO,
        .data_in_num = I2S_PIN_NO_CHANGE,
    };

    err = i2s_set_pin(
        I2S_NUM_AUDIO,
        &pins_audio
    );

    Serial.printf(
        "[I2S] AUDIO set_pin: %s (%d)\n",
        esp_err_to_name(err),
        err
    );
}

// =====================================================
// BELL TONE
// =====================================================
void playBellTone()
{
    const int SAMPLE_RATE = 16000;
    const float FREQ_HZ = 1047.0f;
    const float DURATION_S = 0.3f;

    const int REPEAT = 10;
    const int GAP_MS = 300;

    const float GAIN = 1.0f;

    int samples = (int)(
        SAMPLE_RATE *
        DURATION_S
    );

    int16_t* buf =
        (int16_t*)heap_caps_malloc(
            samples * sizeof(int16_t),
            MALLOC_CAP_SPIRAM
        );

    if (!buf)
    {
        Serial.println(
            "[BELL] malloc failed"
        );

        return;
    }

    for (int i = 0; i < samples; i++)
    {
        float t =
            (float)i /
            SAMPLE_RATE;

        float env = 1.0f;

        if (i < SAMPLE_RATE * 0.01f)
        {
            env =
                (float)i /
                (SAMPLE_RATE * 0.01f);
        }
        else if (
            i >
            samples -
            SAMPLE_RATE * 0.05f
        )
        {
            env =
                (float)(samples - i) /
                (SAMPLE_RATE * 0.05f);
        }

        buf[i] =
            (int16_t)(
                sinf(
                    2.0f *
                    M_PI *
                    FREQ_HZ *
                    t
                ) *
                32767.0f *
                GAIN *
                env
            );
    }

    size_t written = 0;

    for (int r = 0; r < REPEAT; r++)
    {
        i2s_write(
            I2S_NUM_AUDIO,
            buf,
            samples * sizeof(int16_t),
            &written,
            portMAX_DELAY
        );

        vTaskDelay(
            pdMS_TO_TICKS(GAP_MS)
        );
    }

    // Chờ tone cuối phát hết
    uint32_t lastToneMs =
        (uint32_t)(
            ((uint64_t)samples * 1000ULL)
            / SAMPLE_RATE
        );

    vTaskDelay(
        pdMS_TO_TICKS(lastToneMs + 100)
        );

    heap_caps_free(buf);

    i2s_zero_dma_buffer(
        I2S_NUM_AUDIO
        );
}

// =====================================================
// READ EXACT BYTES FROM STREAM BUFFER
//
// Hàm này cực quan trọng.
// Không cho phép lấy nửa frame rồi bỏ.
// =====================================================
static bool streamReadExact(
    uint8_t* dst,
    size_t wanted,
    uint32_t timeoutMs
)
{
    size_t total = 0;

    uint32_t start = millis();

    while (total < wanted)
    {
        // Voice khác takeover
        if (isVoicePlaying())
        {
            return false;
        }

        size_t got =
            xStreamBufferReceive(
                s_streambuf_audio,
                dst + total,
                wanted - total,
                pdMS_TO_TICKS(20)
            );

        if (got > 0)
        {
            total += got;

            continue;
        }

        // WS đã kết thúc và buffer không còn gì.
        if (
            wsAudioDone &&
            xStreamBufferBytesAvailable(
                s_streambuf_audio
            ) == 0
        )
        {
            return false;
        }

        if (
            timeoutMs > 0 &&
            (uint32_t)(
                millis() - start
            ) > timeoutMs
        )
        {
            return false;
        }

        vTaskDelay(
            pdMS_TO_TICKS(1)
        );
    }

    return true;
}

// =====================================================
// WAIT UNTIL FIRST AUDIO DATA
// =====================================================
static bool waitForAudioStart()
{
    uint32_t start = millis();

    while (true)
    {
        if (isVoicePlaying())
        {
            return false;
        }

        size_t available =
            xStreamBufferBytesAvailable(
                s_streambuf_audio
            );

        if (available >= 2)
        {
            return true;
        }

        // WS đã kết thúc mà không có audio.
        if (
            wsAudioDone &&
            available == 0
        )
        {
            return false;
        }

        // Không chờ vô hạn nếu có lỗi
        if (
            (uint32_t)(
                millis() - start
            ) > 5000
        )
        {
            Serial.println(
                "[I2S] Timeout waiting for first audio data"
            );

            return false;
        }

        vTaskDelay(
            pdMS_TO_TICKS(5)
        );
    }
}

// =====================================================
// PREBUFFER
// =====================================================
static void prebufferAudio()
{
    const size_t PREBUFFER_BYTES = 2048;

    uint32_t start = millis();

    while (
        xStreamBufferBytesAvailable(
            s_streambuf_audio
        ) < PREBUFFER_BYTES
    )
    {
        if (isVoicePlaying())
        {
            return;
        }

        // WS gửi xong rồi thì không cần đợi 2048 nữa.
        if (wsAudioDone)
        {
            break;
        }

        if (
            (uint32_t)(
                millis() - start
            ) > 2000
        )
        {
            break;
        }

        vTaskDelay(
            pdMS_TO_TICKS(5)
        );
    }
}

// =====================================================
// I2S WRITER TASK
// =====================================================
void task_i2s_writer(void* arg)
{
    while (true)
    {
        // Must be declared before any possible `goto idle;`
        // to avoid crossing initialization in C++.
        size_t lastWrittenBytes = 0;

        // =================================================
        // VOICE PLAYER HAS PRIORITY
        // =================================================
        if (isVoicePlaying())
        {
            vTaskDelay(
                pdMS_TO_TICKS(20)
            );

            continue;
        }

        // =================================================
        // WAIT AUDIO
        // =================================================
        if (!waitForAudioStart())
        {
            vTaskDelay(
                pdMS_TO_TICKS(20)
            );

            continue;
        }

        if (isVoicePlaying())
        {
            continue;
        }

        // =================================================
        // START MAIN AUDIO PLAYBACK
        // =================================================
        mute_mic = true;

        Serial.printf(
            "[I2S] Playing, buffered=%u\n",
            (unsigned)xStreamBufferBytesAvailable(
                s_streambuf_audio
            )
        );

        // Cho network buffer trước một ít
        prebufferAudio();

        if (isVoicePlaying())
        {
            mute_mic = false;

            goto idle;
        }

        Serial.println(
            "[I2S] Start playback"
        );

        displaySetVideoPlaying(true);

        displayTextStartStreaming();

        // =================================================
        // AUDIO LOOP
        // =================================================
        while (true)
        {
            // =============================================
            // OTHER VOICE TAKES OVER
            // =============================================
            if (isVoicePlaying())
            {
                Serial.println(
                    "[I2S] Voice playing, stop main playback"
                );

                break;
            }

            size_t available =
                xStreamBufferBytesAvailable(
                    s_streambuf_audio
                );

            // =============================================
            // BUFFER EMPTY
            // =============================================
            if (available == 0)
            {
                if (wsAudioDone)
                {
                    Serial.println(
                        "[I2S] WS done + stream empty"
                    );

                    // Không còn compressed audio.
                    // Legacy I2S không có i2s_wait_tx_done(),
                    // nên chờ phần PCM cuối phát hết trước khi clear DMA.
                    Serial.println(
                        "[I2S] Waiting speaker playback drain..."
                    );

                    waitI2sPlaybackDrain(lastWrittenBytes);

                    Serial.println(
                        "[I2S] Speaker drain done"
                    );

                    break;
                }

                // WS vẫn đang truyền.
                vTaskDelay(
                    pdMS_TO_TICKS(2)
                );

                continue;
            }

            // =============================================
            // HEADER NEEDS 2 BYTES
            // =============================================
            if (available < 2)
            {
                // Đợi byte thứ hai.
                vTaskDelay(
                    pdMS_TO_TICKS(1)
                );

                continue;
            }

            // =============================================
            // READ FRAME HEADER
            // =============================================
            uint8_t len_buf[2];

            if (
                !streamReadExact(
                    len_buf,
                    sizeof(len_buf),
                    1000
                )
            )
            {
                // Nếu WS done và hết buffer:
                if (
                    wsAudioDone &&
                    xStreamBufferBytesAvailable(
                        s_streambuf_audio
                    ) == 0
                )
                {
                    Serial.println(
                        "[OPUS] No more frame header"
                    );

                    waitI2sPlaybackDrain(
                        lastWrittenBytes
                    );

                    break;
                }

                continue;
            }

            uint16_t frame_len =
                ((uint16_t)len_buf[0] << 8)
                |
                ((uint16_t)len_buf[1]);

            // =============================================
            // VALIDATE FRAME LENGTH
            // =============================================
            if (
                frame_len == 0 ||
                frame_len >
                OPUS_MAX_FRAME_BYTES
            )
            {
                Serial.printf(
                    "[OPUS] Invalid frame_len: %u\n",
                    frame_len
                );

                // Đây thường là dấu hiệu stream mất sync.
                // Reset session để tránh decode rác mãi.
                break;
            }

            // =============================================
            // READ EXACT OPUS FRAME
            // =============================================
            bool gotFrame =
                streamReadExact(
                    s_opus_frame_buf,
                    frame_len,
                    3000
                );

            if (!gotFrame)
            {
                size_t remaining =
                    xStreamBufferBytesAvailable(
                        s_streambuf_audio
                    );

                Serial.printf(
                    "[OPUS] Incomplete frame: need=%u, remaining=%u, wsDone=%d\n",
                    frame_len,
                    (unsigned)remaining,
                    wsAudioDone
                );

                // Không thể decode một phần frame.
                break;
            }

            // =============================================
            // OPUS DECODE
            // =============================================
            int samples =
                opus_decode(
                    s_opus_dec,
                    s_opus_frame_buf,
                    frame_len,
                    s_pcm_out,
                    OPUS_FRAME_SIZE,
                    0
                );

            if (samples < 0)
            {
                Serial.printf(
                    "[OPUS] Decode error: %d\n",
                    samples
                );

                continue;
            }

            // =============================================
            // GAIN
            // =============================================
            const float gain = 10.0f;

            for (
                int i = 0;
                i < samples;
                i++
            )
            {
                int32_t val =
                    (int32_t)(
                        s_pcm_out[i] *
                        gain
                    );

                if (val > 32767)
                {
                    val = 32767;
                }

                if (val < -32768)
                {
                    val = -32768;
                }

                s_pcm_out[i] =
                    (int16_t)val;
            }

            // =============================================
            // VOICE CHECK BEFORE I2S WRITE
            // =============================================
            if (isVoicePlaying())
            {
                Serial.println(
                    "[I2S] Voice playing before write"
                );

                break;
            }

            // =============================================
            // WRITE PCM TO I2S
            // =============================================
            size_t written = 0;

            esp_err_t err =
                i2s_write(
                    I2S_NUM_AUDIO,
                    s_pcm_out,
                    samples *
                    sizeof(int16_t),
                    &written,
                    portMAX_DELAY
                );

            if (err != ESP_OK)
            {
                Serial.printf(
                    "[I2S] write error: %s\n",
                    esp_err_to_name(err)
                );

                break;
            }

            if (written > 0)
            {
                lastWrittenBytes = written;

                displayTextOnPcmPlayed(
                    written
                );
            }
        }

        // =================================================
        // PLAYBACK FINISH
        // =================================================
        Serial.println(
            "[I2S] Playback done"
        );

        displayTextStopStreaming();

        displaySetVideoPlaying(false);

        displayTextClear();

        // Tại thời điểm này:
        // - compressed stream đã consume xong
        // - DMA đã drain nếu kết thúc bình thường
        xStreamBufferReset(
            s_streambuf_audio
        );

        // Clear sau khi đã drain.
        i2s_zero_dma_buffer(
            I2S_NUM_AUDIO
        );

        mute_mic = false;

        Serial.println(
            "[I2S] Mic unmuted"
        );

        vTaskDelay(
            pdMS_TO_TICKS(50)
        );

        continue;

        // =================================================
        // ABORT / IDLE
        // =================================================
idle:

        displayTextStopStreaming();

        displaySetVideoPlaying(false);

        displayTextClear();

        xStreamBufferReset(
            s_streambuf_audio
        );

        i2s_zero_dma_buffer(
            I2S_NUM_AUDIO
        );

        mute_mic = false;

        vTaskDelay(
            pdMS_TO_TICKS(100)
        );
    }
}