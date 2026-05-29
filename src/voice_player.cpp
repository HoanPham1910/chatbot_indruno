#include "voice_player.h"

#include <SPIFFS.h>
#include "driver/i2s.h"
#include "config.h"

#define I2S_PORT I2S_NUM_AUDIO

static bool s_voice_fs_ready = false;
static bool s_wifi_voice_played = false;
static volatile bool s_voice_playing = false;

bool isVoicePlaying() {
    return s_voice_playing;
}

void playFileHandle(File &file) {
    if (!file) {
        Serial.println("[VOICE] Invalid file handle");
        return;
    }

    s_voice_playing = true;

    Serial.printf(
        "[VOICE] Playing file handle, name=%s, size=%u bytes\n",
        file.name(),
        (unsigned)file.size()
    );

    i2s_start(I2S_PORT);
    i2s_zero_dma_buffer(I2S_PORT);

    uint8_t buf[512];

    while (file.available()) {
        size_t len = file.read(buf, sizeof(buf));

        if (len == 0) {
            break;
        }

        size_t written = 0;

        esp_err_t err = i2s_write(
            I2S_PORT,
            buf,
            len,
            &written,
            portMAX_DELAY
        );

        if (err != ESP_OK) {
            Serial.printf("[VOICE] i2s_write error=%d\n", err);
            break;
        }

        vTaskDelay(1);
    }

    // Đẩy silence cho hết tiếng cuối
    uint8_t silence[512] = {0};

    for (int i = 0; i < 6; i++) {
        size_t written = 0;
        i2s_write(
            I2S_PORT,
            silence,
            sizeof(silence),
            &written,
            portMAX_DELAY
        );
        vTaskDelay(1);
    }

    i2s_zero_dma_buffer(I2S_PORT);

    s_voice_playing = false;

    Serial.println("[VOICE] Done");
}
void listSpiffsFiles() {
    Serial.println("[SPIFFS] ===== FILE LIST =====");

    File root = SPIFFS.open("/");

    if (!root) {
        Serial.println("[SPIFFS] Failed to open root");
        return;
    }

    File file = root.openNextFile();

    while (file) {
        Serial.print("[SPIFFS] ");
        Serial.print(file.name());
        Serial.print(" | size=");
        Serial.println(file.size());

        file = root.openNextFile();
    }

    root.close();

    Serial.println("[SPIFFS] =====================");
}
bool initVoiceFS() {
    if (s_voice_fs_ready) {
        return true;
    }

    if (!SPIFFS.begin(false)) {
        Serial.println("[VOICE] SPIFFS mount failed");
        Serial.println("[VOICE] Try run: Upload Filesystem Image");
        return false;
    }

    Serial.println("[VOICE] SPIFFS mounted");

    listSpiffsFiles();

    File root = SPIFFS.open("/");

    if (!root) {
        Serial.println("[VOICE] Cannot open SPIFFS root");
        return false;
    }

    File file = root.openNextFile();

    while (file) {
        String name = file.name();

        if (name.endsWith("wifi_config.pcm")) {
            Serial.printf(
                "[VOICE] Found %s size=%u\n",
                file.name(),
                (unsigned)file.size()
            );

            file.close();
            root.close();

            s_voice_fs_ready = true;
            return true;
        }

        file = root.openNextFile();
    }

    root.close();

    Serial.println("[VOICE] Missing wifi_config.pcm");
    return false;
}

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
        Serial.printf("[VOICE] Open by path failed or size=0: %s\n", path);
        return;
    }

    playFileHandle(file);

    file.close();
}

void playWifiConfigVoice() {
    if (s_wifi_voice_played) {
        Serial.println("[VOICE] Wifi config voice already played, skip");
        return;
    }

    if (!s_voice_fs_ready) {
        Serial.println("[VOICE] FS not ready, try init...");
        if (!initVoiceFS()) {
            Serial.println("[VOICE] Cannot play wifi voice, FS init failed");
            return;
        }
    }

    File root = SPIFFS.open("/");

    if (!root) {
        Serial.println("[VOICE] Cannot open SPIFFS root");
        return;
    }

    File file = root.openNextFile();

    while (file) {
        String name = file.name();

        if (name.endsWith("wifi_config.pcm")) {
            s_wifi_voice_played = true;

            Serial.printf(
                "[VOICE] Play found file: %s size=%u\n",
                file.name(),
                (unsigned)file.size()
            );

            playFileHandle(file);

            file.close();
            root.close();
            return;
        }

        file = root.openNextFile();
    }

    root.close();

    Serial.println("[VOICE] No wifi_config.pcm found to play");
}