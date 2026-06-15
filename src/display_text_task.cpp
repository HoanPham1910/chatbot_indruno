#include "display_text_task.h"

#include <Arduino.h>
#include <string.h>
#include <ctype.h>

#include "display_task.h"

// =====================================================
// CONFIG
// =====================================================
#define MAX_ANSWER_LEN   2048
#define MAX_WORDS        320
#define MAX_WORD_LEN     32

#define WORDS_PER_PAGE   8
#define PAGE_TIME_MS     2600
// =====================================================
// STATE
// =====================================================
static char answerBuf[MAX_ANSWER_LEN];

static char words[MAX_WORDS][MAX_WORD_LEN];
static int wordCount = 0;

static bool textRunning = false;
static uint32_t streamStartMs = 0;

static int lastPageIndex = -1;

static char lastLine1[64] = "";
static char lastLine2[64] = "";
static char lastLine3[64] = "";
static uint64_t playedPcmBytes = 0;

// =====================================================
// Helper: clear cache text
// =====================================================
static void clearLastLines() {
    lastLine1[0] = '\0';
    lastLine2[0] = '\0';
    lastLine3[0] = '\0';
}

// =====================================================
// Helper: append word to line
// =====================================================
static void appendWordToLine(char* line, size_t lineSize, const char* word) {
    if (!line || !word || word[0] == '\0') {
        return;
    }

    size_t len = strlen(line);
    size_t wlen = strlen(word);

    if (len == 0) {
        if (wlen < lineSize) {
            strncpy(line, word, lineSize - 1);
            line[lineSize - 1] = '\0';
        }
        return;
    }

    // cần thêm khoảng trắng + word
    if (len + 1 + wlen < lineSize) {
        strncat(line, " ", lineSize - strlen(line) - 1);
        strncat(line, word, lineSize - strlen(line) - 1);
    }
}

// =====================================================
// Split answer to words
// =====================================================
static void splitAnswerToWords(const char* answer) {
    wordCount = 0;
    answerBuf[0] = '\0';

    if (!answer || answer[0] == '\0') {
        return;
    }

    strncpy(answerBuf, answer, sizeof(answerBuf) - 1);
    answerBuf[sizeof(answerBuf) - 1] = '\0';

    // Sửa lỗi hiện "\n" trên màn hình
    // Trường hợp server gửi literal backslash+n thay vì newline thật
    for (char* q = answerBuf; *q; q++) {
        if (q[0] == '\\' && q[1] != '\0') {
            if (q[1] == 'n' || q[1] == 'r' || q[1] == 't') {
                q[0] = ' ';
                q[1] = ' ';
                q++;
            }
        }
    }

    char* p = answerBuf;

    while (*p && wordCount < MAX_WORDS) {
        // bỏ khoảng trắng đầu
        while (*p && isspace((unsigned char)*p)) {
            p++;
        }

        if (!*p) {
            break;
        }

        char* start = p;

        // tìm cuối từ
        while (*p && !isspace((unsigned char)*p)) {
            p++;
        }

        int len = p - start;

        if (len > 0) {
            if (len >= MAX_WORD_LEN) {
                len = MAX_WORD_LEN - 1;
            }

            memcpy(words[wordCount], start, len);
            words[wordCount][len] = '\0';
            wordCount++;
        }
    }

    Serial.printf("[DISPLAY_TEXT] Split words: %d\n", wordCount);
}

// =====================================================
// Build page lines: 8 từ / trang, chia 3 / 3 / 2
// =====================================================
static void buildPageLines(
    int pageIndex,
    char* line1,
    char* line2,
    char* line3
) {
    line1[0] = '\0';
    line2[0] = '\0';
    line3[0] = '\0';

    if (wordCount <= 0) {
        return;
    }

    if (pageIndex < 0) {
        pageIndex = 0;
    }

    int start = pageIndex * WORDS_PER_PAGE;

    // Nếu vượt quá cuối thì giữ ở trang cuối
    if (start >= wordCount) {
        int lastPage = (wordCount - 1) / WORDS_PER_PAGE;
        start = lastPage * WORDS_PER_PAGE;
    }

    int count = wordCount - start;

    if (count > WORDS_PER_PAGE) {
        count = WORDS_PER_PAGE;
    }

    // Chia 8 từ thành 3 dòng: 3 / 3 / 2
    for (int i = 0; i < count; i++) {
        const char* w = words[start + i];

        if (i < 3) {
            appendWordToLine(line1, 64, w);
        } else if (i < 6) {
            appendWordToLine(line2, 64, w);
        } else {
            appendWordToLine(line3, 64, w);
        }
    }
}

// =====================================================
// Draw page if changed
// =====================================================
static void drawPageIfChanged(int pageIndex) {
    char line1[64] = "";
    char line2[64] = "";
    char line3[64] = "";

    buildPageLines(pageIndex, line1, line2, line3);

    // Nếu giống y chang lần trước thì không vẽ lại
    if (
        strcmp(line1, lastLine1) == 0 &&
        strcmp(line2, lastLine2) == 0 &&
        strcmp(line3, lastLine3) == 0
    ) {
        return;
    }

    strncpy(lastLine1, line1, sizeof(lastLine1) - 1);
    lastLine1[sizeof(lastLine1) - 1] = '\0';

    strncpy(lastLine2, line2, sizeof(lastLine2) - 1);
    lastLine2[sizeof(lastLine2) - 1] = '\0';

    strncpy(lastLine3, line3, sizeof(lastLine3) - 1);
    lastLine3[sizeof(lastLine3) - 1] = '\0';

    displaySetText(line1, line2, line3);

    Serial.printf(
        "[DISPLAY_TEXT] Page %d: '%s' / '%s' / '%s'\n",
        pageIndex,
        line1,
        line2,
        line3
    );
}

// =====================================================
// Update text by time
// =====================================================
static void updateTextByTime() {
    if (!textRunning || wordCount <= 0) {
        return;
    }

    uint32_t now = millis();
    uint32_t elapsed = now - streamStartMs;

    int pageIndex = elapsed / PAGE_TIME_MS;

    int maxPage = 0;

    if (wordCount > 0) {
        maxPage = (wordCount - 1) / WORDS_PER_PAGE;
    }

    if (pageIndex > maxPage) {
        pageIndex = maxPage;
    }

    if (pageIndex == lastPageIndex) {
        return;
    }

    lastPageIndex = pageIndex;

    drawPageIfChanged(pageIndex);
}

// =====================================================
// Public: prepare streaming text
// Gọi hàm này trước khi bắt đầu phát voice.
// =====================================================
void displayTextPrepareStreaming(const char* answer) {
    splitAnswerToWords(answer);

    textRunning = false;
    streamStartMs = 0;
    playedPcmBytes = 0;
    lastPageIndex = -1;

    clearLastLines();

    Serial.println("[DISPLAY_TEXT] Prepared streaming text");
}

// =====================================================
// Public: start streaming text
// audio_i2s.cpp đang gọi hàm này
// =====================================================
void displayTextStartStreaming() {
    textRunning = true;
    streamStartMs = millis();
    playedPcmBytes = 0;
    lastPageIndex = -1;

    clearLastLines();

    Serial.println("[DISPLAY_TEXT] Start streaming");

    // Hiện trang đầu ngay khi bắt đầu phát loa
    drawPageIfChanged(0);
}

// =====================================================
// Public: update when PCM played
// audio_i2s.cpp đang gọi hàm này
// Bản mới không sync theo byte nữa, chỉ dùng làm trigger update theo thời gian.
// =====================================================
void displayTextOnPcmPlayed(uint32_t pcmBytes) {
    if (!textRunning) {
        return;
    }

    playedPcmBytes += pcmBytes;

    updateTextByTime();
}

// =====================================================
// Public: stop / clear text
// =====================================================
void displayTextClear() {
    textRunning = false;
    streamStartMs = 0;
    playedPcmBytes = 0;
    lastPageIndex = -1;

    clearLastLines();

    displaySetText("Sẵn sàng", "Nhấn giữ nút để nói", "");

    Serial.println("[DISPLAY_TEXT] Clear");
}

// =====================================================
// Compatibility with old code
// =====================================================
void displayTextPrepareAnswer(const char* answer, int totalChunks) {
    (void)totalChunks;
    displayTextPrepareStreaming(answer);
}

void displayTextShowChunk(int chunkIndex) {
    if (wordCount <= 0) {
        return;
    }

    if (chunkIndex < 0) {
        chunkIndex = 0;
    }

    int maxPage = (wordCount - 1) / WORDS_PER_PAGE;

    if (chunkIndex > maxPage) {
        chunkIndex = maxPage;
    }

    drawPageIfChanged(chunkIndex);
}

// =====================================================
// Optional aliases nếu file khác đang gọi tên này
// =====================================================
void displayTextAddPcmBytes(uint32_t pcmBytes) {
    displayTextOnPcmPlayed(pcmBytes);
}

void displayTextSetPcmBytes(uint32_t pcmBytes) {
    playedPcmBytes = pcmBytes;
    updateTextByTime();
}

// =====================================================
// Display text task
// Hiện tại không cần task riêng, nhưng giữ hàm để không lỗi project.
// =====================================================
void startDisplayTextTask() {
    Serial.println("[DISPLAY_TEXT] Task not needed, using time-based update");
}
void displayTextStopStreaming() {
    textRunning = false;
    streamStartMs = 0;
    playedPcmBytes = 0;
    lastPageIndex = -1;

    clearLastLines();
    clearSetText();
    displaySetText("Sẵn sàng", "Nhấn giữ nút để nói", "");

    Serial.println("[DISPLAY_TEXT] Stop streaming -> ready text");
}