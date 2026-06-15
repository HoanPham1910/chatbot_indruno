#include <Arduino.h>
#include "driver/i2s.h"

#include "config.h"
#include "globals.h"

volatile bool wakeWordDetected = false;

void TaskWakeWord(void *pv)
{
    const size_t FRAME_BYTES = 1024;

    int16_t pcm[FRAME_BYTES / 2];

    while(true)
    {
        if(mute_mic)
        {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        if(xEventGroupGetBits(EventGroupI2S) & START_RECORD_BIT)
        {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        size_t bytesRead;

        i2s_read(
            I2S_NUM_MIC,
            pcm,
            FRAME_BYTES,
            &bytesRead,
            pdMS_TO_TICKS(100)
        );

        //
        // Chỗ này sau này thay bằng WakeNet
        //

        bool detected = false;

        if(detected)
        {
            wakeWordDetected = true;

            xEventGroupSetBits(
                EventGroupI2S,
                START_RECORD_BIT
            );

            Serial.println("[WAKE] Hi UTE");
        }
    }
}