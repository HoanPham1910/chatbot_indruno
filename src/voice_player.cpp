#include "voice_player.h"

#include <SPIFFS.h>
#include "driver/i2s.h"
#include "config.h"
#include "opus.h"
#include <algorithm>

#define I2S_PORT I2S_NUM_AUDIO

#define OPUS_FRAME_SAMPLES  960
#define OPUS_MAX_FRAME_SIZE (OPUS_FRAME_SAMPLES * 2)
#define OPUS_MAX_PKT_BYTES  512
#define VOICE_GAIN 2.5f

static bool          s_voice_fs_ready    = false;
static bool          s_wifi_voice_played = false;
static volatile bool s_voice_playing     = false;

bool isVoicePlaying() {
    return s_voice_playing;
}

static void flushI2SSilence() {
    uint8_t silence[512] = {0};
    for (int i = 0; i < 6; i++) {
        size_t written = 0;
        i2s_write(I2S_PORT, silence, sizeof(silence), &written, portMAX_DELAY);
        vTaskDelay(1);
    }
    i2s_zero_dma_buffer(I2S_PORT);
}
static inline void ApplyGain(int16_t *pcm, int samples)
{
    for (int i = 0; i < samples; i++) {
        int32_t v = (int32_t)(pcm[i] * VOICE_GAIN);

        if (v > 32767)
            v = 32767;
        else if (v < -32768)
            v = -32768;

        pcm[i] = (int16_t)v;
    }
}
// ─── SPIFFS utils ─────────────────────────────────────────────────────────────

void listSpiffsFiles() {
    Serial.println("[SPIFFS] ===== FILE LIST =====");
    File root = SPIFFS.open("/");
    if (!root) {
        Serial.println("[SPIFFS] Failed to open root");
        return;
    }
    File file = root.openNextFile();
    while (file) {
        Serial.printf("[SPIFFS] %s | size=%u\n", file.name(), (unsigned)file.size());
        file = root.openNextFile();
    }
    root.close();
    Serial.println("[SPIFFS] =====================");
}

bool initVoiceFS() {
    if (s_voice_fs_ready) return true;

    if (!SPIFFS.begin(false, "/spiffs", 10, "spiffs")) {
        Serial.println("[VOICE] SPIFFS mount failed");
        return false;
    }
    Serial.println("[VOICE] SPIFFS mounted");
    listSpiffsFiles();

    File f = SPIFFS.open("/voice/wifi_config.opus", FILE_READ);
    if (f && f.size() > 0) {
        Serial.printf("[VOICE] Found wifi_config.opus size=%u\n", (unsigned)f.size());
        f.close();
        s_voice_fs_ready = true;
        return true;
    }

    Serial.println("[VOICE] Missing /voice/wifi_config.opus");
    return false;
}

// ─── Opus player ──────────────────────────────────────────────────────────────

void playVoiceFile(const char* path) {
    if (!s_voice_fs_ready) {
        Serial.println("[VOICE] FS not ready, try init...");
        if (!initVoiceFS()) {
            Serial.println("[VOICE] Cannot play, FS init failed");
            return;
        }
    }

    File file = SPIFFS.open(path, FILE_READ);
    if (!file || file.size() == 0) {
        Serial.printf("[VOICE] File not found or empty: %s\n", path);
        return;
    }

    int err = OPUS_OK;
    OpusDecoder *decoder = opus_decoder_create(16000, 1, &err);
    if (err != OPUS_OK || !decoder) {
        Serial.printf("[VOICE] Decoder init failed: %d\n", err);
        file.close();
        return;
    }

    s_voice_playing = true;
    i2s_set_clk(I2S_PORT, 16000, I2S_BITS_PER_SAMPLE_16BIT, I2S_CHANNEL_MONO);
    i2s_start(I2S_PORT);
    i2s_zero_dma_buffer(I2S_PORT);

    Serial.printf("[VOICE] Playing: %s, size=%u bytes\n",
                  file.name(), (unsigned)file.size());

    static uint8_t encoded[OPUS_MAX_PKT_BYTES];
    static int16_t pcm[OPUS_MAX_FRAME_SIZE];
    int frame_count = 0;
    int err_count   = 0;

    while (file.available() >= 2) {
        // Đọc 2-byte frame size header (little-endian)
        uint8_t hdr[2];
        if (file.read(hdr, 2) != 2) break;

        uint16_t frame_size = (uint16_t)hdr[0] | ((uint16_t)hdr[1] << 8);
        if (frame_size == 0 || frame_size > OPUS_MAX_PKT_BYTES) {
            Serial.printf("[VOICE] Bad frame size=%u at frame %d\n", frame_size, frame_count);
            break;
        }

        if ((size_t)file.read(encoded, frame_size) != frame_size) {
            Serial.println("[VOICE] Unexpected EOF");
            break;
        }

        int samples = opus_decode(decoder, encoded, frame_size,
                          pcm, OPUS_MAX_FRAME_SIZE, 0);
        if (samples < 0) {
            Serial.printf("[VOICE] Decode error=%d frame=%d\n", samples, frame_count);
            if (++err_count > 5) break;
            continue;
        }

        ApplyGain(pcm, samples);

        size_t written = 0;
        esp_err_t werr = i2s_write(I2S_PORT,
                                pcm,
                                samples * sizeof(int16_t),
                                &written,
                                portMAX_DELAY);
        if (werr != ESP_OK) {
            Serial.printf("[VOICE] i2s_write error=%d\n", werr);
            break;
        }

        frame_count++;
        err_count = 0;
        vTaskDelay(1);
    }

    flushI2SSilence();
    opus_decoder_destroy(decoder);
    file.close();
    s_voice_playing = false;

    Serial.printf("[VOICE] Done — %d frames\n", frame_count);
}

// ─── Public API ───────────────────────────────────────────────────────────────

void playWifiConfigVoice() {
    if (s_wifi_voice_played) {
        Serial.println("[VOICE] Wifi config voice already played, skip");
        return;
    }
    s_wifi_voice_played = true;
    playVoiceFile("/voice/wifi_config.opus");
}

void playSuccessVoice() {
    playVoiceFile("/voice/success.opus");
}