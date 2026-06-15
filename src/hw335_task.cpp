#include "hw335_task.h"
#include "HW335.h"

TaskHandle_t hRGB = NULL;

volatile bool rgb_recording = false;
volatile bool rgb_ota = false;
void TaskRGB(void* pv)
{
    HW335_Init();

    while(true)
    {
        if(rgb_recording)
        {
            HW335_LedSequence();
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}


void TaskOTA(void* pv)
{
    HW335_Init();

    while(true)
    {
        if(rgb_ota)
        {
            HW335_OTA();
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}