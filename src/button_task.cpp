#include <Arduino.h>

#include "config.h"
#include "globals.h"
#include "button_task.h"

//  * File khai báo task đọc nút BOOT.
void TaskButton(void* param) {
    pinMode(BOOT_BTN, INPUT_PULLUP);

    bool last = true;

    while (true) {
        bool pressed = digitalRead(BOOT_BTN) == LOW;

        if (pressed && !last) {
            if (mute_mic) {
                Serial.println("[BTN] Busy — ignored");
            } else {
                xEventGroupSetBits(EventGroupI2S, START_RECORD_BIT);
            }
        } else if (!pressed && last) {
            xEventGroupClearBits(EventGroupI2S, START_RECORD_BIT);
        }

        last = pressed;

        vTaskDelay(pdMS_TO_TICKS(20));
    }
}