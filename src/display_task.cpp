#include "display_task.h"

#include <Arduino.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_GC9A01A.h>

#include "avatar_frames.h"
#include "FontMaker.h"

// =====================================================
// TFT PIN CONFIG
// =====================================================
#define TFT_CS    13
#define TFT_DC    10
#define TFT_RST   12
#define TFT_MOSI  46
#define TFT_SCK    3
#define TFT_LED    8

#define IMG_X      60
#define IMG_Y       0
#define FRAME_DELAY 100
#define IDLE_FRAME_INDEX  0
// =====================================================
// DISPLAY OBJECT
// =====================================================
static Adafruit_GC9A01A tft(TFT_CS, TFT_DC, TFT_RST);

// 120 x 120 x 2 = 28800 bytes
static uint16_t frameBuffer[FRAME_WIDTH * FRAME_HEIGHT];
static SemaphoreHandle_t displayMutex = NULL;
static int currentFrame = 0;
static unsigned long lastFrameTime = 0;
static unsigned long fpsTimer = 0;
static int fpsCount = 0;

static bool displayReady = false;
TaskHandle_t displayTaskHandle = NULL;
static volatile bool videoPlaying = false;
static bool idleFrameDrawn = false;
// =====================================================
// TEXT STATE
// =====================================================
static char textLine1[64] = "Xin chào !";
static char textLine2[64] = "Tôi là trợ lý";
static char textLine3[64] = "AI của bạn.";

// =====================================================
// FontMaker pixel callback
// =====================================================
static void setpx(int16_t x, int16_t y, uint16_t color) {
    tft.drawPixel(x, y, color);
}

static MakeFont myfont(&setpx);

// =====================================================
// Push frame nhanh
// =====================================================
static void pushPixelsFast(
    int16_t x,
    int16_t y,
    int16_t w,
    int16_t h,
    uint16_t* buf
) {
    tft.startWrite();
    tft.setAddrWindow(x, y, w, h);

    for (int i = 0; i < w * h; i++) {
        tft.SPI_WRITE16(buf[i]);
    }

    tft.endWrite();
}

// =====================================================
// Draw text area
// =====================================================
static void drawTextArea() {
    tft.fillRect(0, 121, 240, 115, 0x0000);
    tft.drawFastHLine(0, 120, 240, 0x4208);

    myfont.set_font(Microsoft_Sans_Serif_14);

    auto centerText = [&](const char* text, int y) {
        int w = myfont.getLength(text);
        myfont.print((240 - w) / 2, y, text, 0xFFFF, 0x0000);
    };

    centerText(textLine1, 148);
    centerText(textLine2, 168);
    centerText(textLine3, 188);
}

// =====================================================
// Public: đổi text trên màn hình
// =====================================================
void displaySetText(const char* line1, const char* line2, const char* line3) {
    if (line1) {
        strncpy(textLine1, line1, sizeof(textLine1) - 1);
        textLine1[sizeof(textLine1) - 1] = '\0';
    }

    if (line2) {
        strncpy(textLine2, line2, sizeof(textLine2) - 1);
        textLine2[sizeof(textLine2) - 1] = '\0';
    }

    if (line3) {
        strncpy(textLine3, line3, sizeof(textLine3) - 1);
        textLine3[sizeof(textLine3) - 1] = '\0';
    }

    if (displayReady && displayMutex) {
        if (xSemaphoreTake(displayMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
            drawTextArea();
            xSemaphoreGive(displayMutex);
        }
    }
}
void displaySetVideoPlaying(bool enable) {
    videoPlaying = enable;

    if (enable) {
        idleFrameDrawn = false;
        currentFrame = 0;
        lastFrameTime = millis();
    } else {
        idleFrameDrawn = false;
        currentFrame = IDLE_FRAME_INDEX;
    }
}
static void drawIdleFrame() {
    memcpy(
        frameBuffer,
        frames[IDLE_FRAME_INDEX],
        FRAME_WIDTH * FRAME_HEIGHT * sizeof(uint16_t)
    );

    if (displayMutex) {
        if (xSemaphoreTake(displayMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
            pushPixelsFast(
                IMG_X,
                IMG_Y,
                FRAME_WIDTH,
                FRAME_HEIGHT,
                frameBuffer
            );

            xSemaphoreGive(displayMutex);
        }
    } else {
        pushPixelsFast(
            IMG_X,
            IMG_Y,
            FRAME_WIDTH,
            FRAME_HEIGHT,
            frameBuffer
        );
    }

    currentFrame = IDLE_FRAME_INDEX;
}
// =====================================================
// Init display
// =====================================================
void initDisplay() {
    Serial.println("[DISPLAY] Init...");
    if (displayMutex == NULL) {
        displayMutex = xSemaphoreCreateMutex();
        assert(displayMutex);
    }
    pinMode(TFT_LED, OUTPUT);
    digitalWrite(TFT_LED, HIGH);

    SPI.begin(TFT_SCK, -1, TFT_MOSI, TFT_CS);
    SPI.setFrequency(80000000);

    tft.begin();
    tft.setRotation(0);
    tft.fillScreen(0x0000);

    uint16_t BG_COLOR = 0xB596;

    tft.fillRect(0, 0, IMG_X, 124, BG_COLOR);
    tft.fillRect(
        IMG_X + FRAME_WIDTH,
        0,
        240 - (IMG_X + FRAME_WIDTH),
        124,
        BG_COLOR
    );

    int videoBottom = IMG_Y + FRAME_HEIGHT;

    if (videoBottom < 124) {
        tft.fillRect(0, videoBottom, 240, 124 - videoBottom, BG_COLOR);
    }

    // Hiển thị frame đầu tiên
    memcpy(
        frameBuffer,
        frames[0],
        FRAME_WIDTH * FRAME_HEIGHT * sizeof(uint16_t)
    );

    pushPixelsFast(IMG_X, IMG_Y, FRAME_WIDTH, FRAME_HEIGHT, frameBuffer);

    currentFrame = 0;
    idleFrameDrawn = true;
    if (displayMutex) {
        if (xSemaphoreTake(displayMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            pushPixelsFast(
                IMG_X,
                IMG_Y,
                FRAME_WIDTH,
                FRAME_HEIGHT,
                frameBuffer
            );

            xSemaphoreGive(displayMutex);
        }
    }
    drawTextArea();

    currentFrame = 0;
    lastFrameTime = millis();
    fpsTimer = millis();
    fpsCount = 0;

    displayReady = true;

    Serial.println("[DISPLAY] Ready");
}

// =====================================================
// Display animation task
// =====================================================
void TaskDisplayAvatar(void* pv) {
    Serial.println("[DISPLAY] Task started");

    while (true) {
        if (!displayReady) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        // =====================================================
        // Không phát loa: chỉ giữ frame đầu tiên
        // =====================================================
       if (!videoPlaying) {
            if (!idleFrameDrawn) {
                drawIdleFrame();

                fpsCount = 0;
                fpsTimer = millis();
                idleFrameDrawn = true;
            }

            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        // =====================================================
        // Đang phát loa: chạy animation
        // =====================================================
        unsigned long now = millis();

        if (now - lastFrameTime >= FRAME_DELAY) {
            memcpy(
                frameBuffer,
                frames[currentFrame],
                FRAME_WIDTH * FRAME_HEIGHT * sizeof(uint16_t)
            );

            pushPixelsFast(
                IMG_X,
                IMG_Y,
                FRAME_WIDTH,
                FRAME_HEIGHT,
                frameBuffer
            );

            currentFrame = (currentFrame + 1) % FRAME_COUNT;
            lastFrameTime = now;

            fpsCount++;

            if (now - fpsTimer >= 1000) {
                Serial.printf("[DISPLAY] FPS: %d\n", fpsCount);
                fpsCount = 0;
                fpsTimer = now;
            }
        }

        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

// =====================================================
// Start display task
// =====================================================
void startDisplayTask() {
    if (displayTaskHandle != NULL) {
        Serial.println("[DISPLAY] Task already running");
        return;
    }

    xTaskCreatePinnedToCore(
        TaskDisplayAvatar,
        "display",
        16 * 1024,
        NULL,
        1,
        &displayTaskHandle,
        0
    );
}