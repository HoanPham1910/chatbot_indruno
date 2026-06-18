#pragma once

#include <Arduino.h>
#include "driver/i2s.h"


//  * File cấu hình chung của toàn bộ project.
// WiFi
extern const char* ssid;
extern const char* password;
extern const char* groqApiKey;


// Server
#define SERVER_HOST  "192.168.1.159"
// #define SERVER_HOST  "45.76.152.99"
#define SERVER_PORT  8019

// Event bits
#define START_RECORD_BIT  BIT0
#define START_AUDIO_BIT   BIT1
#define BOOT_BTN          0
#define TOUCH_PIN         2

#define TAG               "main"

// MIC Config
#define I2S_NUM_MIC      I2S_NUM_0
#define I2S_WS_MIC       4
#define I2S_SCK_MIC      5
#define I2S_SD_MIC       6
#define SAMPLE_RATE_MIC  16000
#define RECORD_SECONDS   10
#define BUF_SIZE_MIC     (SAMPLE_RATE_MIC * RECORD_SECONDS * 2)

#define MIC_CHANNELS 1
#define MIC_BITS_PER_SAMPLE 16
#define OPUS_FRAME_MS 60
#define OPUS_BITRATE 24000
// Audio Out Config
#define I2S_NUM_AUDIO    I2S_NUM_1
#define I2S_BCLK_AUDIO   GPIO_NUM_15
#define I2S_LRC_AUDIO    GPIO_NUM_7
#define I2S_DOUT_AUDIO   GPIO_NUM_16
#define BUF_SIZE_AUDIO   (64 * 1024)

// Opus Config
#define SAMPLE_RATE_AUDIO    16000
#define OPUS_SAMPLE_RATE     16000
#define OPUS_CHANNELS        1
#define OPUS_FRAME_SIZE      960
#define OPUS_MAX_FRAME_BYTES 4000