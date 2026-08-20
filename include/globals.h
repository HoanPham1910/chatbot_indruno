#pragma once

#include <Arduino.h>
#include <WebSocketsClient.h>
#include "freertos/event_groups.h"
#include "freertos/stream_buffer.h"
#include "opus.h"
#include "config.h"
#include "driver/i2s_std.h"

extern i2s_chan_handle_t g_i2s_rx;
extern i2s_chan_handle_t g_i2s_tx;
extern uint8_t*      s_mic_buf;
extern uint8_t*      s_wav_buff;
extern OpusDecoder*  s_opus_dec;
extern int16_t       s_pcm_out[OPUS_FRAME_SIZE * 2];
extern uint8_t       s_opus_frame_buf[OPUS_MAX_FRAME_BYTES];
extern volatile int systemBusyCount;
extern volatile uint32_t lastActivityMs;
extern StreamBufferHandle_t s_streambuf_record;
extern StreamBufferHandle_t s_streambuf_audio;
extern StaticStreamBuffer_t s_streambuf_record_struct;
extern StaticStreamBuffer_t s_streambuf_audio_struct;
extern EventGroupHandle_t   EventGroupI2S;
extern WebSocketsClient     wsAudio;
extern volatile bool systemInitDone;
extern volatile bool wakeWordDetected;
extern volatile bool wsAudioDone;
extern volatile bool wsAudioActive;
extern volatile bool mute_mic;

extern char wsSessionPath[128];
extern portMUX_TYPE wsPathMux;


void SystemBusyBegin();
void SystemBusyEnd();