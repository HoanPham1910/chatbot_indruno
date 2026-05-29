#include "opus_encode.h"

#include <opus.h>

#include "config.h"
#include "esp_log.h"
#include "esp_heap_caps.h"

static const char* OPUS_TAG = "OPUS_ENC";

bool encodePcmToLengthPrefixedOpus(
    uint8_t* pcmData,
    size_t pcmLen,
    uint8_t* outData,
    size_t outMaxLen,
    size_t* outLen
) {
    if (!pcmData || pcmLen == 0 || !outData || outMaxLen == 0 || !outLen) {
        return false;
    }

    *outLen = 0;

    const int sampleRate = SAMPLE_RATE_MIC;
    const int channels = MIC_CHANNELS;
    const int frameMs = OPUS_FRAME_MS;

    const int frameSamples = sampleRate * frameMs / 1000;
    const int bytesPerSample = 2;
    const int frameBytes = frameSamples * channels * bytesPerSample;

    if (frameBytes <= 0) {
        ESP_LOGE(OPUS_TAG, "invalid frameBytes");
        return false;
    }

    int err = 0;

    OpusEncoder* enc = opus_encoder_create(
        sampleRate,
        channels,
        OPUS_APPLICATION_VOIP,
        &err
    );

    if (!enc || err != OPUS_OK) {
        ESP_LOGE(OPUS_TAG, "opus_encoder_create failed: %d", err);
        return false;
    }

    opus_encoder_ctl(enc, OPUS_SET_BITRATE(OPUS_BITRATE));
    opus_encoder_ctl(enc, OPUS_SET_COMPLEXITY(3));
    opus_encoder_ctl(enc, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));

    const int maxPacketSize = 512;

    uint8_t* packet = (uint8_t*)heap_caps_malloc(
        maxPacketSize,
        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT
    );

    if (!packet) {
        ESP_LOGE(OPUS_TAG, "malloc packet failed");
        opus_encoder_destroy(enc);
        return false;
    }

    size_t inOff = 0;
    size_t outOff = 0;

    while (inOff + frameBytes <= pcmLen) {
        const int16_t* pcmFrame = (const int16_t*)(pcmData + inOff);

        int packetLen = opus_encode(
            enc,
            pcmFrame,
            frameSamples,
            packet,
            maxPacketSize
        );

        if (packetLen < 0) {
            ESP_LOGE(OPUS_TAG, "opus_encode failed: %d", packetLen);
            heap_caps_free(packet);
            opus_encoder_destroy(enc);
            return false;
        }

        if (outOff + 2 + packetLen > outMaxLen) {
            ESP_LOGE(OPUS_TAG, "opus output buffer full");
            heap_caps_free(packet);
            opus_encoder_destroy(enc);
            return false;
        }

        outData[outOff++] = (packetLen >> 8) & 0xFF;
        outData[outOff++] = packetLen & 0xFF;

        memcpy(outData + outOff, packet, packetLen);
        outOff += packetLen;

        inOff += frameBytes;
    }

    heap_caps_free(packet);
    opus_encoder_destroy(enc);

    *outLen = outOff;

    ESP_LOGI(
        OPUS_TAG,
        "PCM %u bytes -> LP-OPUS %u bytes",
        (unsigned)pcmLen,
        (unsigned)*outLen
    );

    return *outLen > 0;
}