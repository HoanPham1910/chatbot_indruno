#include "globals.h"


//  * File khai báo các biến global dùng chung giữa nhiều module.

uint8_t*      s_mic_buf       = NULL;
uint8_t*      s_wav_buff      = NULL;
OpusDecoder*  s_opus_dec      = NULL;
int16_t       s_pcm_out[OPUS_FRAME_SIZE * 2];
uint8_t       s_opus_frame_buf[OPUS_MAX_FRAME_BYTES];

StreamBufferHandle_t s_streambuf_record = NULL;
StreamBufferHandle_t s_streambuf_audio  = NULL;
StaticStreamBuffer_t s_streambuf_record_struct;
StaticStreamBuffer_t s_streambuf_audio_struct;
EventGroupHandle_t   EventGroupI2S      = NULL;
WebSocketsClient     wsAudio;

volatile bool systemInitDone = false;
volatile bool wsAudioDone   = false;
volatile bool wsAudioActive = false;
volatile bool mute_mic      = false;
volatile bool wakeWordDetected = false;
char wsSessionPath[128] = "/audio/ws/none";
portMUX_TYPE wsPathMux = portMUX_INITIALIZER_UNLOCKED;

// Phần màn hình ngủ//
volatile int systemBusyCount = 0;
volatile uint32_t lastActivityMs = 0;

void SystemBusyBegin()
{
    systemBusyCount++;
}

void SystemBusyEnd()
{
    if (systemBusyCount > 0)
    {
        systemBusyCount--;

        if (systemBusyCount == 0)
        {
            lastActivityMs = millis();
        }
    }
}