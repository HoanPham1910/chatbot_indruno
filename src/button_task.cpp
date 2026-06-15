#include <Arduino.h>

#include "config.h"
#include "globals.h"
#include "button_task.h"
#include "display_task.h"
#include "HW335.h"

void TaskButton(void* param) {
    pinMode(BOOT_BTN, INPUT_PULLUP);

    // Module touch OUT: không chạm = 0, chạm = 1
    pinMode(TOUCH_PIN, INPUT);

    bool lastPressed = false;
    bool recording = false;

    while (true) {
        bool bootPressed = digitalRead(BOOT_BTN) == LOW;
        bool touchPressed = digitalRead(TOUCH_PIN) == HIGH;

        // Giữ BOOT hoặc chạm touch đều bắt đầu thu
        bool pressed = bootPressed || touchPressed;

        // Nhấn/chạm -> bắt đầu thu âm
        if (pressed && !lastPressed && !recording) {
            displayWakeup();
            if (mute_mic) {
                Serial.println("[BTN/TOUCH] Busy — ignored");
            } else {
                Serial.println("[BTN/TOUCH] Start record");
                rgb_recording = true;
                xEventGroupSetBits(EventGroupI2S, START_RECORD_BIT);
                
                setText("", "Đang thu âm ...", "");
                recording = true;
            }
        }

        // Thả nút / bỏ chạm -> dừng thu âm
        else if (!pressed && lastPressed && recording) {
            Serial.println("[BTN/TOUCH] Stop record");
            rgb_recording = false;
            xEventGroupClearBits(EventGroupI2S, START_RECORD_BIT);

            clearSetText();
            displaySetText("", "Đang suy nghĩ ...", "");

            recording = false;
        }

        lastPressed = pressed;

        vTaskDelay(pdMS_TO_TICKS(20));
    }
}