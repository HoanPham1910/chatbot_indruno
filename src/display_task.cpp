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
// =====================================================
// TFT PIN CONFIG
// =====================================================
#define TFT_CS    13
#define TFT_DC    10
#define TFT_RST   12
#define TFT_MOSI  46
#define TFT_SCK    3
// #define TFT_LED    8

#define IMG_X      60
#define IMG_Y       0
#define FRAME_DELAY 100

// =====================================================
// BOTTOM CONFIG
// bottom_rgb hiện tại: 220 x 140
// BOTTOM_X = 10, BOTTOM_Y = 100
// Avatar chỉ vẽ cao tới y = 99 để không đè vào bottom
// =====================================================
#define BOTTOM_X        ((240 - PICTURE3_RESIZE_WIDTH) / 2)
#define BOTTOM_Y        (240 - PICTURE3_RESIZE_HEIGHT)
#define BOTTOM_W        PICTURE3_RESIZE_WIDTH
#define BOTTOM_H        PICTURE3_RESIZE_HEIGHT
#define AVATAR_VISIBLE_H (BOTTOM_Y - IMG_Y)

// Vùng chữ cần phục hồi khi text đổi.
// Chỉ restore vùng này, không load lại full bottom nên hết nháy đen.
#define TEXT_CLEAR_Y    138
#define TEXT_CLEAR_H     88

// =====================================================
// DISPLAY OBJECT
// =====================================================
static Adafruit_GC9A01A tft(TFT_CS, TFT_DC, TFT_RST);

// 120 x 120 x 2 = 28800 bytes
static uint16_t frameBuffer[FRAME_WIDTH * FRAME_HEIGHT];
static SemaphoreHandle_t displayMutex = NULL;

TaskHandle_t displayTaskHandle = NULL;

static int currentFrame = 0;
static unsigned long lastFrameTime = 0;
static unsigned long fpsTimer = 0;
static int fpsCount = 0;

static bool displayReady = false;
static volatile bool videoPlaying = false;
static bool idleFrameDrawn = false;
static bool wifiIconVisible = true;
static bool wifiIconConnected = false;
static bool screenSleeping = false;

enum DisplayMode
{
    DISPLAY_MODE_NORMAL,
    DISPLAY_MODE_CLOCK
};

static DisplayMode displayMode = DISPLAY_MODE_NORMAL;

#define SCREEN_TIMEOUT_MS 20000   // 20 giây
// =====================================================
// WIFI ICON CONFIG
// =====================================================
#define WIFI_ICON_X 190
#define WIFI_ICON_Y 40
#define WIFI_ICON_W 36
#define WIFI_ICON_H 32
#define WIFI_COLOR_3BAR 0x07E0  // xanh lá
#define WIFI_COLOR_2BAR 0xFD20  // cam
#define WIFI_COLOR_1BAR 0xFBE0  // đỏ nhạt / cam đỏ nhạt
#define WIFI_COLOR_0BAR 0xF800  // đỏ
// =====================================================
// TEXT STATE
// setTextActive = true  => displaySetText không được vẽ đè
// setTextActive = false => displaySetText hoạt động bình thường
// =====================================================
static char textLine1[64] = "";
static char textLine2[64] = "";
static char textLine3[64] = "";
static bool setTextActive = false;

// =====================================================
// Forward declarations
// =====================================================
static void drawIdleFrame();
static void drawWifiIconIfNeeded();
static void drawBottomBackground();
static void restoreTextBackgroundOnly();
static void drawTextArea(bool fullRefresh);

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
    const uint16_t* buf
) {
    tft.startWrite();
    tft.setAddrWindow(x, y, w, h);

    for (int i = 0; i < w * h; i++) {
        tft.SPI_WRITE16(buf[i]);
    }

    tft.endWrite();
}

// =====================================================
// Draw WiFi icon overlay
// connected = true  -> xanh
// connected = false -> đỏ
// =====================================================
static void drawArc(
    int cx,
    int cy,
    int radius,
    int startAngle,
    int endAngle,
    uint16_t color
) {
    for (int a = startAngle; a <= endAngle; a++) {
        float rad = a * PI / 180.0f;

        int px = cx + cos(rad) * radius;
        int py = cy + sin(rad) * radius;

        tft.drawPixel(px, py, color);
    }
}

static void restoreWifiIconBackground() {
    tft.fillRect(
        WIFI_ICON_X - 4,
        WIFI_ICON_Y - 4,
        WIFI_ICON_W + 8,
        WIFI_ICON_H + 8,
        0xB596
    );
}
static void drawWifiDot(int x, int y, uint16_t color) {
    tft.fillCircle(x + 12, y + 18, 2, color);
}

static void drawWifi1Bar(int x, int y, uint16_t color) {
    drawWifiDot(x, y, color);

    // Vạch 1 - cung nhỏ
    drawArc(x + 12, y + 20, 6, 240, 300, color);
    drawArc(x + 12, y + 20, 7, 240, 300, color);
    drawArc(x + 12, y + 20, 8, 240, 300, color);
}

static void drawWifi2Bars(int x, int y, uint16_t color) {
    drawWifiDot(x, y, color);

    // Vạch 1
    drawArc(x + 12, y + 20, 6, 240, 300, color);
    drawArc(x + 12, y + 20, 7, 240, 300, color);
    drawArc(x + 12, y + 20, 8, 240, 300, color);

    // Vạch 2
    drawArc(x + 12, y + 20, 12, 240, 300, color);
    drawArc(x + 12, y + 20, 13, 240, 300, color);
    drawArc(x + 12, y + 20, 14, 240, 300, color);
}

static void drawWifi3Bars(int x, int y, uint16_t color) {
    drawWifiDot(x, y, color);

    // Vạch 1
    drawArc(x + 12, y + 20, 6, 240, 300, color);
    drawArc(x + 12, y + 20, 7, 240, 300, color);
    drawArc(x + 12, y + 20, 8, 240, 300, color);

    // Vạch 2
    drawArc(x + 12, y + 20, 12, 240, 300, color);
    drawArc(x + 12, y + 20, 13, 240, 300, color);
    drawArc(x + 12, y + 20, 14, 240, 300, color);

    // Vạch 3
    drawArc(x + 12, y + 20, 18, 240, 300, color);
    drawArc(x + 12, y + 20, 19, 240, 300, color);
    drawArc(x + 12, y + 20, 20, 240, 300, color);
}
static void drawWifiIcon(bool connected) {
    int x = WIFI_ICON_X;
    int y = WIFI_ICON_Y;

    int bars = wifiBars;

    if (!connected) {
        bars = 0;
    }

    if (bars < 0) bars = 0;
    if (bars > 3) bars = 3;

    uint16_t color;

    if (bars == 3) {
        color = WIFI_COLOR_3BAR;
    } else if (bars == 2) {
        color = WIFI_COLOR_2BAR;
    } else if (bars == 1) {
        color = WIFI_COLOR_1BAR;
    } else {
        color = WIFI_COLOR_0BAR;
    }

    restoreWifiIconBackground();

    if (bars == 3) {
        drawWifi3Bars(x, y, color);
    } else if (bars == 2) {
        drawWifi2Bars(x, y, color);
    } else if (bars == 1) {
        drawWifi1Bar(x, y, color);
    } else {
        drawWifiDot(x, y, color);
    }
}
// =====================================================
// Draw WiFi icon nếu đang bật
// Gọi hàm này sau khi vẽ frame avatar
// =====================================================
static void drawWifiIconIfNeeded() {
    if (!wifiIconVisible) {
        return;
    }

    drawWifiIcon(wifiIconConnected);
}
// =====================================================
// Public: bật / tắt icon WiFi
// visible: true/false
// connected: true = xanh, false = đỏ
// =====================================================
void displaySetWifiIcon(bool visible, bool connected) {
    if (displayMode == DISPLAY_MODE_CLOCK)
    {
        return;
    }
    if (!displayReady || !displayMutex) {
        return;
    }

    if (xSemaphoreTake(displayMutex, pdMS_TO_TICKS(100)) == pdTRUE) {

        wifiIconVisible = visible;
        wifiIconConnected = connected;

        if (wifiIconVisible) {
            drawWifiIcon(wifiIconConnected);
        } else {
            idleFrameDrawn = false;
        }

        xSemaphoreGive(displayMutex);
    }
}

// =====================================================
// Draw bottom background full
// Ảnh 220x140 vẽ từ x=10, y=100 -> y=239
// Chỉ gọi lúc init/full refresh, KHÔNG gọi mỗi lần text đổi.
// =====================================================
static void drawBottomBackground() {
    // Xóa 2 mép trái/phải vì ảnh bottom chỉ rộng 220px
    tft.fillRect(0, BOTTOM_Y, 240, BOTTOM_H, 0x0000);

    pushPixelsFast(
        BOTTOM_X,
        BOTTOM_Y,
        BOTTOM_W,
        BOTTOM_H,
        bottom_rgb
    );
}

// =====================================================
// Chỉ restore vùng nền phía sau chữ
// Không load lại full bottom nên giảm nháy đen khi text đổi.
// =====================================================
static void restoreTextBackgroundOnly() {
    int clearY = TEXT_CLEAR_Y;
    int clearH = TEXT_CLEAR_H;

    // Giới hạn vùng clear nằm trong bottom
    if (clearY < BOTTOM_Y) {
        int diff = BOTTOM_Y - clearY;
        clearY += diff;
        clearH -= diff;
    }

    if (clearY + clearH > BOTTOM_Y + BOTTOM_H) {
        clearH = (BOTTOM_Y + BOTTOM_H) - clearY;
    }

    if (clearH <= 0) {
        return;
    }

    // Xóa 2 mép trái/phải vùng chữ vì ảnh bottom chỉ rộng 220px
    if (BOTTOM_X > 0) {
        tft.fillRect(0, clearY, BOTTOM_X, clearH, 0x0000);
        tft.fillRect(BOTTOM_X + BOTTOM_W, clearY, 240 - (BOTTOM_X + BOTTOM_W), clearH, 0x0000);
    }

    int srcY = clearY - BOTTOM_Y;
    const uint16_t* imgPtr = bottom_rgb + (srcY * BOTTOM_W);

    pushPixelsFast(
        BOTTOM_X,
        clearY,
        BOTTOM_W,
        clearH,
        imgPtr
    );
}

// =====================================================
// Draw text area
// fullRefresh = true  -> vẽ lại full bottom
// fullRefresh = false -> chỉ restore vùng chữ rồi in chữ mới
// =====================================================
static void drawTextArea(bool fullRefresh) {
    if (fullRefresh) {
        drawBottomBackground();
    } else {
        restoreTextBackgroundOnly();
    }

    myfont.set_font(Microsoft_Sans_Serif_14);

    auto centerText = [&](const char* text, int y) {
        if (!text || text[0] == '\0') {
            return;
        }

        int w = myfont.getLength(text);
        int x = (240 - w) / 2;

        const uint16_t ORANGE_DARK = 0xF421;  // #F6850C RGB565

        // In đậm giả, không nền đen
        myfont.print(x,     y, text, ORANGE_DARK);
        myfont.print(x + 1, y, text, ORANGE_DARK);
    };

    centerText(textLine1, 150);
    centerText(textLine2, 172);
    centerText(textLine3, 194);
}

// =====================================================
// Internal helper: ghi text vào buffer + vẽ ra màn hình
// nullptr = giữ nguyên dòng cũ
// ""      = xóa dòng đó
// =====================================================
static void writeText(
    const char* line1,
    const char* line2,
    const char* line3
) {
    if (displayMode == DISPLAY_MODE_CLOCK)
    {
        return;
    }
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
            // Chỉ restore vùng chữ, không vẽ lại full bottom
            drawTextArea(false);
            xSemaphoreGive(displayMutex);
        }
    }
}

// =====================================================
// setText: text ưu tiên
// Khi gọi hàm này, displaySetText sẽ bị chặn
// =====================================================
void setText(
    const char* line1,
    const char* line2,
    const char* line3
) {
    setTextActive = true;
    writeText(line1, line2, line3);
}

// =====================================================
// clearSetText: mở khóa cho displaySetText hoạt động lại
// =====================================================
void clearSetText() {
    setTextActive = false;
}

// =====================================================
// displaySetText: text mặc định / text hệ thống
// Nếu setText đang active thì không vẽ đè
// =====================================================
void displaySetText(
    const char* line1,
    const char* line2,
    const char* line3
) {
    if (setTextActive) {
        return;
    }

    writeText(line1, line2, line3);
}

// =====================================================
// Vẽ frame idle cố định = frame_00
// Chỉ vẽ phần avatar phía trên, không đè xuống bottom.
// =====================================================
static void drawIdleFrame() {
    if (displayMode == DISPLAY_MODE_CLOCK)
    {
        return;
    }
    memcpy(
        frameBuffer,
        frame_00,
        FRAME_WIDTH * FRAME_HEIGHT * sizeof(uint16_t)
    );

    pushPixelsFast(
        IMG_X,
        IMG_Y,
        FRAME_WIDTH,
        AVATAR_VISIBLE_H,
        frameBuffer
    );

    drawWifiIconIfNeeded();

    currentFrame = 0;
    idleFrameDrawn = true;
}

// =====================================================
// Bật / tắt animation avatar
// =====================================================
void displaySetVideoPlaying(bool enable) {
    videoPlaying = enable;

    if (enable) {
        // Bắt đầu từ frame 1 để tránh vừa bật là đứng frame_00
        currentFrame = 1;
        lastFrameTime = millis();
        idleFrameDrawn = false;

        Serial.println("[DISPLAY] Video ON");
    } else {
        videoPlaying = false;
        currentFrame = 0;
        idleFrameDrawn = false;

        Serial.println("[DISPLAY] Video OFF -> draw frame_00");

        if (displayReady && displayMutex) {
            if (xSemaphoreTake(displayMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
                drawIdleFrame();
                xSemaphoreGive(displayMutex);
            }
        }
    }
}

// =====================================================
// Init display
// =====================================================
static void drawNormalScreen()
{
    uint16_t BG_COLOR = 0xB596;

    tft.fillScreen(0x0000);

    // nền 2 bên avatar
    tft.fillRect(0, 0, IMG_X, BOTTOM_Y, BG_COLOR);

    tft.fillRect(
        IMG_X + FRAME_WIDTH,
        0,
        240 - (IMG_X + FRAME_WIDTH),
        BOTTOM_Y,
        BG_COLOR
    );

    drawIdleFrame();

    drawTextArea(true);

    drawWifiIconIfNeeded();
}
static void drawClockScreen()
{
    tft.fillScreen(0x0000);

    myfont.set_font(Microsoft_Sans_Serif_14);

    String timeStr = "12:34";

    int w = myfont.getLength(timeStr.c_str());

    int x = (240 - w) / 2;

    myfont.print(x, 110, timeStr.c_str(), 0xFFFF);
}
void initDisplay() {
    Serial.println("[DISPLAY] Init...");

    if (displayMutex == NULL) {
        displayMutex = xSemaphoreCreateMutex();
        assert(displayMutex);
    }

    // pinMode(TFT_LED, OUTPUT);
    // digitalWrite(TFT_LED, HIGH);

    SPI.begin(TFT_SCK, -1, TFT_MOSI, TFT_CS);
    SPI.setFrequency(80000000);

    tft.begin();
    tft.setRotation(0);
    tft.fillScreen(0x0000);

    uint16_t BG_COLOR = 0xB596;

    // Chỉ tô nền hai bên vùng avatar tới trước bottom
    tft.fillRect(0, 0, IMG_X, BOTTOM_Y, BG_COLOR);
    tft.fillRect(
        IMG_X + FRAME_WIDTH,
        0,
        240 - (IMG_X + FRAME_WIDTH),
        BOTTOM_Y,
        BG_COLOR
    );

    currentFrame = 0;
    lastFrameTime = millis();
    fpsTimer = millis();
    fpsCount = 0;
    idleFrameDrawn = false;

    displayReady = true;
    lastActivityMs = millis();

    if (xSemaphoreTake(displayMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        // drawIdleFrame();
        // drawTextArea(true);   // lần đầu vẽ full bottom + text
        drawNormalScreen();
        xSemaphoreGive(displayMutex);
    }

    Serial.println("[DISPLAY] Ready");
}

// =====================================================
// Display animation task
// =====================================================
void TaskDisplayAvatar(void* pv) {
    Serial.println("[DISPLAY] Task started");

    while (true) {
        if (!screenSleeping &&
            systemBusyCount == 0 &&
            millis() - lastActivityMs > SCREEN_TIMEOUT_MS) {
            displaySleep();
            }
        // if (screenSleeping){
        //     vTaskDelay(pdMS_TO_TICKS(100));
        //     continue;
        // }
        if (displayMode == DISPLAY_MODE_CLOCK)
        {
            static uint32_t lastClockUpdate = 0;

            if (millis() - lastClockUpdate > 1000)
            {
                if (displayMutex &&
                    xSemaphoreTake(displayMutex, pdMS_TO_TICKS(100)) == pdTRUE)
                {
                    drawClockScreen();

                    xSemaphoreGive(displayMutex);
                }

                lastClockUpdate = millis();
            }

            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        if (!displayReady) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }   

        // Không phát loa: giữ frame_00 cố định
        if (!videoPlaying) {
            if (!idleFrameDrawn) {
                if (displayMutex) {
                    if (xSemaphoreTake(displayMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
                        drawIdleFrame();

                        fpsCount = 0;
                        fpsTimer = millis();

                        xSemaphoreGive(displayMutex);
                    }
                }
            }

            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        // Đang phát loa: chạy animation
        unsigned long now = millis();

        if (now - lastFrameTime >= FRAME_DELAY) {
            memcpy(
                frameBuffer,
                frames[currentFrame],
                FRAME_WIDTH * FRAME_HEIGHT * sizeof(uint16_t)
            );

            if (displayMutex) {
                if (xSemaphoreTake(displayMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
                    pushPixelsFast(
                        IMG_X,
                        IMG_Y,
                        FRAME_WIDTH,
                        AVATAR_VISIBLE_H,
                        frameBuffer
                    );

                    drawWifiIconIfNeeded();

                    xSemaphoreGive(displayMutex);
                }
            } else {
                pushPixelsFast(
                    IMG_X,
                    IMG_Y,
                    FRAME_WIDTH,
                    AVATAR_VISIBLE_H,
                    frameBuffer
                );

                drawWifiIconIfNeeded();
            }

            currentFrame = (currentFrame + 1) % FRAME_COUNT;


            if (currentFrame == 0) {
                currentFrame = 1;
            }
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
        1
    );
}
void displayWakeup()
{
    lastActivityMs = millis();


    lastActivityMs = millis();

    switchToNormalMode();
    idleFrameDrawn = false;

    Serial.println("[DISPLAY] Wakeup");
}
void displaySleep()
{
    // if (screenSleeping)
    //     return;

    // screenSleeping = true;

    // tft.sleepDisplay();

    // digitalWrite(TFT_LED, LOW);
    switchToClockMode();
    Serial.println("[DISPLAY] Sleep");
}

void switchToClockMode()
{
    if (displayMode == DISPLAY_MODE_CLOCK)
        return;

    displayMode = DISPLAY_MODE_CLOCK;

    drawClockScreen();

    Serial.println("[DISPLAY] CLOCK MODE");
}

void switchToNormalMode()
{
    if (displayMode == DISPLAY_MODE_NORMAL)
        return;

    displayMode = DISPLAY_MODE_NORMAL;

    idleFrameDrawn = false;

    if (displayMutex &&
        xSemaphoreTake(displayMutex, pdMS_TO_TICKS(100)) == pdTRUE)
    {
        tft.fillScreen(0x0000);

        drawNormalScreen();

        xSemaphoreGive(displayMutex);
    }

    Serial.println("[DISPLAY] NORMAL MODE");
}