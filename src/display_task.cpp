#include "display_task.h"

#include <Arduino.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_GC9A01A.h>

#include "avatar_frames.h"
#include "FontMaker.h"
#include "bottom_rgb.h"
#include "wifi_config.h"
#include "globals.h"
#include "sleep_screen.h"
#include "timer_ntp.h"
#include <Fonts/FreeSansBold18pt7b.h>

// ── Pin config ──────────────────────────────────────
#define TFT_CS   13
#define TFT_DC   10
#define TFT_RST  12
#define TFT_MOSI 46
#define TFT_SCK   3

// ── Layout ──────────────────────────────────────────
#define IMG_X            60
#define IMG_Y             0
#define FRAME_DELAY     100
#define BOTTOM_X        ((240 - PICTURE3_RESIZE_WIDTH) / 2)
#define BOTTOM_Y        (240 - PICTURE3_RESIZE_HEIGHT)
#define BOTTOM_W        PICTURE3_RESIZE_WIDTH
#define BOTTOM_H        PICTURE3_RESIZE_HEIGHT
#define AVATAR_VISIBLE_H (BOTTOM_Y - IMG_Y)
#define TEXT_CLEAR_Y    138
#define TEXT_CLEAR_H     88
#define SCREEN_TIMEOUT_MS 20000

// ── WiFi icon ────────────────────────────────────────
#define WIFI_ICON_X 190
#define WIFI_ICON_Y  40
#define WIFI_ICON_W  36
#define WIFI_ICON_H  32
#define WIFI_COLOR_3BAR 0x07E0
#define WIFI_COLOR_2BAR 0xFD20
#define WIFI_COLOR_1BAR 0xFBE0
#define WIFI_COLOR_0BAR 0xF800

// ── Objects / state ──────────────────────────────────
static Adafruit_GC9A01A tft(TFT_CS, TFT_DC, TFT_RST);
static uint16_t frameBuffer[FRAME_WIDTH * FRAME_HEIGHT];
static SemaphoreHandle_t displayMutex = NULL;

TaskHandle_t displayTaskHandle = NULL;

static int  currentFrame   = 0;
static unsigned long lastFrameTime = 0;
static unsigned long fpsTimer      = 0;
static int  fpsCount       = 0;

static bool displayReady      = false;
static volatile bool videoPlaying  = false;
static bool idleFrameDrawn    = false;
static bool sleepScreenDrawn  = false;
static bool wifiIconVisible   = true;
static bool wifiIconConnected = false;

enum DisplayMode { DISPLAY_MODE_NORMAL, DISPLAY_MODE_CLOCK };
static DisplayMode displayMode = DISPLAY_MODE_NORMAL;

static char textLine1[64] = "";
static char textLine2[64] = "";
static char textLine3[64] = "";
static bool setTextActive = false;
static char lastClockText[16] = "";

// ── Sleep screen registry ────────────────────────────
struct SleepScreenDef {
    const uint16_t* pixels;
    uint16_t        textColor;
};

static const SleepScreenDef sleepScreens[] = {
    { image__83b06802_9891_4ed0_98c0_7f329f11d686_pixels, 0xB8C3 },  // day
    { image_f5cd4925_fb52_41b0_ae5a_513595a5e985_pixels,  0xB8C3 },  // night
    // thêm màn hình mới vào đây
};
static constexpr int SLEEP_SCREEN_COUNT = sizeof(sleepScreens) / sizeof(sleepScreens[0]);

static int              currentSleepScreen  = 0;
static const uint16_t*  activeSleepPixels   = sleepScreens[0].pixels;
static uint16_t         activeSleepTextColor = sleepScreens[0].textColor;
static TaskHandle_t     sleepRotateTaskHandle = NULL;

// ── Forward declarations ─────────────────────────────
static void drawIdleFrame();
static void drawWifiIconIfNeeded();
static void drawBottomBackground();
static void restoreTextBackgroundOnly();
static void drawTextArea(bool fullRefresh);
static void drawNormalScreen();
static void drawClockScreen();
static void rotateSleepScreen();

// ── FontMaker ────────────────────────────────────────
static void setpx(int16_t x, int16_t y, uint16_t color) { tft.drawPixel(x, y, color); }
static MakeFont myfont(&setpx);

// ── Helpers ──────────────────────────────────────────
static void pushPixelsFast(int16_t x, int16_t y, int16_t w, int16_t h, const uint16_t* buf) {
    tft.startWrite();
    tft.setAddrWindow(x, y, w, h);
    for (int i = 0; i < w * h; i++) tft.SPI_WRITE16(buf[i]);
    tft.endWrite();
}

static void drawArc(int cx, int cy, int r, int a0, int a1, uint16_t c) {
    for (int a = a0; a <= a1; a++) {
        float rad = a * PI / 180.0f;
        tft.drawPixel(cx + cos(rad) * r, cy + sin(rad) * r, c);
    }
}

// ── WiFi icon drawing ────────────────────────────────
static void drawWifiDot(int x, int y, uint16_t c) { tft.fillCircle(x + 12, y + 18, 2, c); }

static void drawWifiBars(int x, int y, uint16_t c, int bars) {
    drawWifiDot(x, y, c);
    int radii[][2] = {{6,8},{12,14},{18,20}};
    for (int i = 0; i < bars; i++)
        for (int r = radii[i][0]; r <= radii[i][1]; r++)
            drawArc(x + 12, y + 20, r, 240, 300, c);
}

static void drawWifiIcon(bool connected) {
    int bars = connected ? wifiBars : 0;
    bars = constrain(bars, 0, 3);
    uint16_t colors[] = {WIFI_COLOR_0BAR, WIFI_COLOR_1BAR, WIFI_COLOR_2BAR, WIFI_COLOR_3BAR};
    tft.fillRect(WIFI_ICON_X - 4, WIFI_ICON_Y - 4, WIFI_ICON_W + 8, WIFI_ICON_H + 8, 0xB596);
    drawWifiBars(WIFI_ICON_X, WIFI_ICON_Y, colors[bars], bars);
}

static void drawWifiIconIfNeeded() {
    if (wifiIconVisible) drawWifiIcon(wifiIconConnected);
}

void displaySetWifiIcon(bool visible, bool connected) {
    if (displayMode == DISPLAY_MODE_CLOCK || !displayReady || !displayMutex) return;
    if (xSemaphoreTake(displayMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        wifiIconVisible   = visible;
        wifiIconConnected = connected;
        if (visible) drawWifiIcon(connected);
        else idleFrameDrawn = false;
        xSemaphoreGive(displayMutex);
    }
}

// ── Bottom / text area ───────────────────────────────
static void drawBottomBackground() {
    tft.fillRect(0, BOTTOM_Y, 240, BOTTOM_H, 0x0000);
    pushPixelsFast(BOTTOM_X, BOTTOM_Y, BOTTOM_W, BOTTOM_H, bottom_rgb);
}

static void restoreTextBackgroundOnly() {
    int y = TEXT_CLEAR_Y, h = TEXT_CLEAR_H;
    if (y < BOTTOM_Y) { h -= (BOTTOM_Y - y); y = BOTTOM_Y; }
    if (y + h > BOTTOM_Y + BOTTOM_H) h = (BOTTOM_Y + BOTTOM_H) - y;
    if (h <= 0) return;
    if (BOTTOM_X > 0) {
        tft.fillRect(0, y, BOTTOM_X, h, 0x0000);
        tft.fillRect(BOTTOM_X + BOTTOM_W, y, 240 - (BOTTOM_X + BOTTOM_W), h, 0x0000);
    }
    pushPixelsFast(BOTTOM_X, y, BOTTOM_W, h, bottom_rgb + (y - BOTTOM_Y) * BOTTOM_W);
}

static void drawTextArea(bool fullRefresh) {
    if (fullRefresh) drawBottomBackground();
    else             restoreTextBackgroundOnly();

    myfont.set_font(Microsoft_Sans_Serif_14);
    const uint16_t COLOR = 0xF421;

    auto center = [&](const char* t, int y) {
        if (!t || !t[0]) return;
        int x = (240 - myfont.getLength(t)) / 2;
        myfont.print(x,     y, t, COLOR);
        myfont.print(x + 1, y, t, COLOR);
    };

    center(textLine1, 150);
    center(textLine2, 172);
    center(textLine3, 194);
}

// ── Text API ─────────────────────────────────────────
static void writeText(const char* l1, const char* l2, const char* l3) {
    if (displayMode == DISPLAY_MODE_CLOCK) return;
    auto copy = [](char* dst, const char* src, size_t n) {
        if (src) { strncpy(dst, src, n - 1); dst[n - 1] = '\0'; }
    };
    copy(textLine1, l1, sizeof(textLine1));
    copy(textLine2, l2, sizeof(textLine2));
    copy(textLine3, l3, sizeof(textLine3));
    if (displayReady && displayMutex &&
        xSemaphoreTake(displayMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        drawTextArea(false);
        xSemaphoreGive(displayMutex);
    }
}

void setText(const char* l1, const char* l2, const char* l3) {
    setTextActive = true;
    writeText(l1, l2, l3);
}

void clearSetText() { setTextActive = false; }

void displaySetText(const char* l1, const char* l2, const char* l3) {
    if (!setTextActive) writeText(l1, l2, l3);
}

// ── Frame drawing ────────────────────────────────────
static void drawIdleFrame() {
    if (displayMode == DISPLAY_MODE_CLOCK) return;
    memcpy(frameBuffer, frame_00, FRAME_WIDTH * FRAME_HEIGHT * sizeof(uint16_t));
    pushPixelsFast(IMG_X, IMG_Y, FRAME_WIDTH, AVATAR_VISIBLE_H, frameBuffer);
    drawWifiIconIfNeeded();
    currentFrame   = 0;
    idleFrameDrawn = true;
}

static void drawNormalScreen() {
    const uint16_t BG = 0xB596;
    tft.fillScreen(0x0000);
    tft.fillRect(0, 0, IMG_X, BOTTOM_Y, BG);
    tft.fillRect(IMG_X + FRAME_WIDTH, 0, 240 - (IMG_X + FRAME_WIDTH), BOTTOM_Y, BG);
    drawIdleFrame();
    drawTextArea(true);
    drawWifiIconIfNeeded();
}

static void drawClockScreen() {
    if (sleepScreenDrawn) return;
    tft.fillScreen(0x0000);
    tft.drawRGBBitmap(0, 1, activeSleepPixels, 240, 240);
    sleepScreenDrawn = true;
    lastClockText[0] = 0;
}

// ── Sleep text ───────────────────────────────────────
void displaySleepText(const char* txt) {
    if (!txt || !txt[0]) return;
    if (strcmp(txt, lastClockText) == 0) return;

    tft.setFont(&FreeSansBold18pt7b);
    int16_t x1, y1; uint16_t w, h;
    tft.getTextBounds(txt, 0, 0, &x1, &y1, &w, &h);
    int x = (240 - (int)w) / 2;

    pushPixelsFast(0, 83, 240, 55, &activeSleepPixels[(83 - 1) * 240]);

    tft.setTextColor(activeSleepTextColor);
    tft.setCursor(x, 128);
    tft.print(txt);

    strcpy(lastClockText, txt);
}

// ── Sleep screen rotate ──────────────────────────────
static void rotateSleepScreen() {
    currentSleepScreen   = (currentSleepScreen + 1) % SLEEP_SCREEN_COUNT;
    activeSleepPixels    = sleepScreens[currentSleepScreen].pixels;
    activeSleepTextColor = sleepScreens[currentSleepScreen].textColor;
    sleepScreenDrawn     = false;
    lastClockText[0]     = 0;
}
void toggleSleepScreen() {
    if (displayMutex && xSemaphoreTake(displayMutex, pdMS_TO_TICKS(200)) == pdTRUE) {
        rotateSleepScreen();
        Serial.printf("[TEST] Sleep screen -> %d\n", currentSleepScreen);
        xSemaphoreGive(displayMutex);
    }
}
// ── Public control ───────────────────────────────────
void displaySetVideoPlaying(bool enable) {
    videoPlaying = enable;
    if (enable) {
        currentFrame   = 1;
        lastFrameTime  = millis();
        idleFrameDrawn = false;
    } else {
        currentFrame   = 0;
        idleFrameDrawn = false;
        if (displayReady && displayMutex &&
            xSemaphoreTake(displayMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
            drawIdleFrame();
            xSemaphoreGive(displayMutex);
        }
    }
}

void switchToClockMode() {
    if (displayMode == DISPLAY_MODE_CLOCK) return;
    displayMode      = DISPLAY_MODE_CLOCK;
    sleepScreenDrawn = false;
    lastClockText[0] = 0;
}

void switchToNormalMode() {
    if (displayMode == DISPLAY_MODE_NORMAL) return;
    displayMode    = DISPLAY_MODE_NORMAL;
    idleFrameDrawn = false;
    if (displayMutex && xSemaphoreTake(displayMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        tft.fillScreen(0x0000);
        drawNormalScreen();
        xSemaphoreGive(displayMutex);
    }
}

void displayWakeup() {
    lastActivityMs = millis();
    switchToNormalMode();
    idleFrameDrawn = false;
}

void displaySleep() { switchToClockMode(); }

// ── Init ─────────────────────────────────────────────
void initDisplay() {

    
    if (!displayMutex) { displayMutex = xSemaphoreCreateMutex(); assert(displayMutex); }

    SPI.begin(TFT_SCK, -1, TFT_MOSI, TFT_CS);
    SPI.setFrequency(80000000);
    tft.begin();
    tft.setRotation(0);
    currentFrame   = 0;
    lastFrameTime  = millis();
    fpsTimer       = millis();
    displayReady   = true;
    lastActivityMs = millis();
    if (xSemaphoreTake(displayMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        drawNormalScreen();
        xSemaphoreGive(displayMutex);
    }
}

// ── Display task ─────────────────────────────────────
void TaskDisplayAvatar(void* pv) {
    static unsigned long lastTextUpdate = 0;
    static bool textShown = false;

    while (true) {
        if (systemInitDone && systemBusyCount == 0 && millis() - lastActivityMs > SCREEN_TIMEOUT_MS)
            displaySleep();

        if (Serial.available()) {
            char cmd = Serial.read();
            if (cmd == '1') {
                if (displayMutex && xSemaphoreTake(displayMutex, pdMS_TO_TICKS(200)) == pdTRUE) {
                    rotateSleepScreen();
                    Serial.printf("[TEST] Sleep screen -> %d\n", currentSleepScreen);
                    xSemaphoreGive(displayMutex);
                }
            }
        }

        if (displayMode == DISPLAY_MODE_CLOCK) {
            if (!sleepScreenDrawn && displayMutex &&
                xSemaphoreTake(displayMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
                drawClockScreen();
                textShown = false;
                xSemaphoreGive(displayMutex);
            }

            unsigned long now = millis();
            if (!textShown || now - lastTextUpdate >= 1000) {
                if (displayMutex &&
                    xSemaphoreTake(displayMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
                    String clockText = getClockText();
                    displaySleepText(clockText.c_str());
                    lastTextUpdate = now;
                    textShown = true;
                    xSemaphoreGive(displayMutex);
                }
            }

            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }

        if (!displayReady) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }

        if (!videoPlaying) {
            if (!idleFrameDrawn && displayMutex &&
                xSemaphoreTake(displayMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
                drawIdleFrame();
                fpsCount = 0; fpsTimer = millis();
                xSemaphoreGive(displayMutex);
            }
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        unsigned long now = millis();
        if (now - lastFrameTime >= FRAME_DELAY) {
            memcpy(frameBuffer, frames[currentFrame], FRAME_WIDTH * FRAME_HEIGHT * sizeof(uint16_t));
            if (displayMutex && xSemaphoreTake(displayMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
                pushPixelsFast(IMG_X, IMG_Y, FRAME_WIDTH, AVATAR_VISIBLE_H, frameBuffer);
                drawWifiIconIfNeeded();
                xSemaphoreGive(displayMutex);
            }
            currentFrame = (currentFrame + 1) % FRAME_COUNT;
            if (currentFrame == 0) currentFrame = 1;
            lastFrameTime = now;
            if (++fpsCount, now - fpsTimer >= 1000) { fpsCount = 0; fpsTimer = now; }
        }

        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void startDisplayTask() {
    if (displayTaskHandle) return;
    xTaskCreatePinnedToCore(TaskDisplayAvatar, "display", 8 * 1024, NULL, 1, &displayTaskHandle, 1);
}

// ── Sleep rotate task ────────────────────────────────
static void TaskSleepRotate(void* pv) {
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(60000));

        if (displayMode != DISPLAY_MODE_CLOCK) continue;

        if (displayMutex && xSemaphoreTake(displayMutex, pdMS_TO_TICKS(200)) == pdTRUE) {
            rotateSleepScreen();
            xSemaphoreGive(displayMutex);
        }
    }
}

void startSleepRotateTask() {
    if (sleepRotateTaskHandle) return;
    xTaskCreatePinnedToCore(
        TaskSleepRotate, "sleepRotate",
        2 * 1024, NULL, 1,
        &sleepRotateTaskHandle, 1
    );
}