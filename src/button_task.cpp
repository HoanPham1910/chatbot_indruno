#include <Arduino.h>

#include "config.h"
#include "globals.h"
#include "button_task.h"
#include "display_task.h"
#include "display_text_task.h"
#include "HW335.h"

// Auto-stop timeout for wake word triggered recording (ms)
#define WW_AUTO_STOP_MS  5000

void TaskButton(void* param) {
    pinMode(BOOT_BTN, INPUT_PULLUP);

    // Module touch OUT: không chạm = 0, chạm = 1
    pinMode(TOUCH_PIN, INPUT);

    bool lastPressed = false;
    bool recording = false;
    bool wwTriggered = false;       // true when wake word started this recording
    uint32_t wwStartMs = 0;         // timestamp when wake word recording started

    while (true) {
        bool bootPressed = digitalRead(BOOT_BTN) == LOW;
        bool touchPressed = digitalRead(TOUCH_PIN) == HIGH;

        // Giữ BOOT hoặc chạm touch đều bắt đầu thu
        bool pressed = bootPressed || touchPressed;

        // === WAKE WORD triggered recording (auto-started by wakeword_fetch_task) ===
        if (wakeWordDetected && !recording && !pressed) {
            Serial.println("[WW] Auto-start record");
            recording = true;
            wwTriggered = true;
            wwStartMs = millis();
            wakeWordDetected = false;  // consume the flag
        }

        // === Auto-stop for wake word recording ===
        if (recording && wwTriggered && !pressed) {
            if (millis() - wwStartMs > WW_AUTO_STOP_MS) {
                Serial.println("[WW] Auto-stop record (timeout)");
                rgb_recording = false;
                xEventGroupClearBits(EventGroupI2S, START_RECORD_BIT);

                clearSetText();
                displaySetText("", "Đang suy nghĩ ...", "");

                recording = false;
                wwTriggered = false;
            }
        }

        // === BUTTON/TOUCH press -> start recording ===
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
                wwTriggered = false;  // button-triggered, not wake word
            }
        }

        // === BUTTON/TOUCH release -> stop recording ===
        else if (!pressed && lastPressed && recording && !wwTriggered) {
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