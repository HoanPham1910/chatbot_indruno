#include "display_text_task.h"

#include <Arduino.h>
#include <string.h>

#include "config.h"
#include "display_task.h"

// =====================================================
// CONFIG
// =====================================================
#define TEXT_QUEUE_LEN          8
#define MAX_ANSWER_LEN          768
#define MAX_WORDS               120
#define MAX_WORD_LEN            32

// Tốc độ chữ ước lượng.
// 3.2 từ/giây khá gần giọng nói tiếng Việt bình thường.
// Nếu chữ chạy nhanh quá: giảm 3.2 xuống 2.8
// Nếu chữ chạy chậm quá: tăng 3.2 lên 3.8
#define TEXT_WORDS_PER_SECOND   3.2f

// Không vẽ text quá dày, tránh tranh SPI/TFT
#define TEXT_UPDATE_MS          120
#define WORDS_PER_PAGE 10

// =====================================================
// EVENT
// =====================================================
enum TextEventType : uint8_t {
    TEXT_EVT_START = 1,
    TEXT_EVT_PCM   = 2,
    TEXT_EVT_STOP  = 3,
    TEXT_EVT_CLEAR = 4
};

typedef struct {
    TextEventType type;
    uint32_t bytes;
} text_event_t;

// =====================================================
// STATE
// =====================================================
static QueueHandle_t textQueue = NULL;
static TaskHandle_t textTaskHandle = NULL;

static char answerBuf[MAX_ANSWER_LEN];

static char words[MAX_WORDS][MAX_WORD_LEN];
static int wordCount = 0;

static bool textRunning = false;
static uint64_t playedPcmBytes = 0;

static int lastShownWords = -1;
static uint32_t lastDrawMs = 0;

// PCM byte mỗi giây
static const float PCM_BYTES_PER_SECOND =
    (float)SAMPLE_RATE_AUDIO * 2.0f * (float)OPUS_CHANNELS;

// =====================================================
// Utility: reset words
// =====================================================
static void resetWords() {
    for (int i = 0; i < MAX_WORDS; i++) {
        words[i][0] = '\0';
    }

    wordCount = 0;
}

// =====================================================
// Cắt answer thành từng word
// Không cắt giữa chữ UTF-8 vì strtok cắt theo dấu cách
// =====================================================
static void splitAnswerToWords(const char* answer) {
    resetWords();

    if (!answer) return;

    strncpy(answerBuf, answer, sizeof(answerBuf) - 1);
    answerBuf[sizeof(answerBuf) - 1] = '\0';

    char* token = strtok(answerBuf, " ");

    while (token && wordCount < MAX_WORDS) {
        strncpy(words[wordCount], token, MAX_WORD_LEN - 1);
        words[wordCount][MAX_WORD_LEN - 1] = '\0';

        wordCount++;
        token = strtok(NULL, " ");
    }

    Serial.printf("[TEXT] Prepared streaming words=%d\n", wordCount);

    for (int i = 0; i < wordCount; i++) {
        Serial.printf("[TEXT] word %02d: %s\n", i + 1, words[i]);
    }
}

// =====================================================
// Build 3 dòng subtitle từ các word gần vị trí hiện tại
// Kiểu hiển thị: sliding window, chỉ hiện phần đang nói gần nhất
// =====================================================

static void buildSubtitleLines(int shownWords, char* l1, char* l2, char* l3) {
    l1[0] = '\0';
    l2[0] = '\0';
    l3[0] = '\0';

    if (wordCount <= 0 || shownWords <= 0) {
        return;
    }

    if (shownWords > wordCount) {
        shownWords = wordCount;
    }

    int pageIndex = (shownWords - 1) / WORDS_PER_PAGE;
    int startWord = pageIndex * WORDS_PER_PAGE;
    int endWord = startWord + WORDS_PER_PAGE;

    if (endWord > wordCount) {
        endWord = wordCount;
    }

    const int lineMax = 24; // nếu chữ vẫn dài, giảm xuống 20 hoặc 22

    char* lines[3] = { l1, l2, l3 };
    int lineIndex = 0;

    for (int i = startWord; i < endWord && lineIndex < 3; i++) {
        int currLen = strlen(lines[lineIndex]);
        int wordLen = strlen(words[i]);

        // Nếu 1 từ quá dài, cắt ngắn để tránh tràn màn hình
        char safeWord[MAX_WORD_LEN];
        strncpy(safeWord, words[i], sizeof(safeWord) - 1);
        safeWord[sizeof(safeWord) - 1] = '\0';

        if (wordLen > lineMax) {
            safeWord[lineMax] = '\0';
            wordLen = strlen(safeWord);
        }

        if (currLen == 0) {
            strncat(lines[lineIndex], safeWord, 63);
        } else if (currLen + 1 + wordLen <= lineMax) {
            strncat(lines[lineIndex], " ", 63 - strlen(lines[lineIndex]));
            strncat(lines[lineIndex], safeWord, 63 - strlen(lines[lineIndex]));
        } else {
            lineIndex++;

            if (lineIndex >= 3) {
                break;
            }

            strncat(lines[lineIndex], safeWord, 63);
        }
    }
}
// =====================================================
// Update text theo số PCM byte đã phát
// =====================================================
static void updateTextByPcmProgress() {
    if (!textRunning || wordCount <= 0) {
        return;
    }

    uint32_t now = millis();

    if (now - lastDrawMs < TEXT_UPDATE_MS) {
        return;
    }

    lastDrawMs = now;

    float playedSeconds = (float)playedPcmBytes / PCM_BYTES_PER_SECOND;

    int shownWords = (int)(playedSeconds * TEXT_WORDS_PER_SECOND) + 1;

    if (shownWords < 1) {
        shownWords = 1;
    }

    if (shownWords > wordCount) {
        shownWords = wordCount;
    }

    int pageIndex = (shownWords - 1) / WORDS_PER_PAGE;

    if (pageIndex == lastShownWords) {
        return;
    }

    lastShownWords = pageIndex;

    char line1[64];
    char line2[64];
    char line3[64];

    buildSubtitleLines(shownWords, line1, line2, line3);

    displaySetText(line1, line2, line3);

    Serial.printf(
        "[TEXT] page=%d time=%.2fs bytes=%llu words=%d/%d\n",
        pageIndex + 1,
        playedSeconds,
        playedPcmBytes,
        shownWords,
        wordCount
    );
}

// =====================================================
// Public API
// =====================================================
void displayTextPrepareStreaming(const char* answer) {
    splitAnswerToWords(answer);

    playedPcmBytes = 0;
    lastShownWords = -1;
    lastDrawMs = 0;
    textRunning = false;
}

void displayTextStartStreaming() {
    if (!textQueue) return;

    text_event_t ev;
    ev.type = TEXT_EVT_START;
    ev.bytes = 0;

    xQueueSend(textQueue, &ev, 0);
}

void displayTextOnPcmPlayed(size_t bytes) {
    if (!textQueue || bytes == 0) return;

    text_event_t ev;
    ev.type = TEXT_EVT_PCM;
    ev.bytes = (uint32_t)bytes;

    // Nếu queue đầy thì bỏ qua event nhỏ, lần sau vẫn tiếp tục.
    // Không block task I2S.
    xQueueSend(textQueue, &ev, 0);
}

void displayTextStopStreaming() {
    if (!textQueue) return;

    text_event_t ev;
    ev.type = TEXT_EVT_STOP;
    ev.bytes = 0;

    xQueueSend(textQueue, &ev, 0);
}

void displayTextClear() {
    if (!textQueue) {
        displaySetText("Xin chào !", "Tôi là trợ lý", "AI của bạn.");
        return;
    }

    text_event_t ev;
    ev.type = TEXT_EVT_CLEAR;
    ev.bytes = 0;

    xQueueSend(textQueue, &ev, 0);
}

// =====================================================
// API cũ: giữ lại để khỏi lỗi compile
// Không dùng cho streaming mới
// =====================================================
void displayTextPrepareAnswer(const char* answer, int totalChunks) {
    (void)totalChunks;
    displayTextPrepareStreaming(answer);
}

void displayTextShowChunk(int chunkIndex) {
    (void)chunkIndex;
    // Không dùng nữa trong mode streaming theo PCM
}

// =====================================================
// Task
// =====================================================
static void TaskDisplayText(void* pv) {
    text_event_t ev;

    while (true) {
        if (xQueueReceive(textQueue, &ev, portMAX_DELAY) == pdTRUE) {
            switch (ev.type) {
                case TEXT_EVT_START:
                    playedPcmBytes = 0;
                    lastShownWords = -1;
                    lastDrawMs = 0;
                    textRunning = true;

                    Serial.println("[TEXT] Streaming start");

                    updateTextByPcmProgress();
                    break;

                case TEXT_EVT_PCM:
                    if (textRunning) {
                        playedPcmBytes += ev.bytes;
                        updateTextByPcmProgress();
                    }
                    break;

                case TEXT_EVT_STOP:
                    textRunning = false;

                    // Khi phát xong, hiện hết câu một nhịp cuối.
                    if (wordCount > 0) {
                        char line1[64];
                        char line2[64];
                        char line3[64];

                        buildSubtitleLines(wordCount, line1, line2, line3);
                        displaySetText(line1, line2, line3);
                    }

                    Serial.println("[TEXT] Streaming stop");
                    break;

                case TEXT_EVT_CLEAR:
                    textRunning = false;
                    displaySetText("Xin chào !", "Tôi là trợ lý", "AI của bạn.");
                    break;

                default:
                    break;
            }
        }
    }
}

void startDisplayTextTask() {
    if (textQueue == NULL) {
        textQueue = xQueueCreate(TEXT_QUEUE_LEN, sizeof(text_event_t));
        assert(textQueue);
    }

    if (textTaskHandle != NULL) {
        return;
    }

    xTaskCreatePinnedToCore(
        TaskDisplayText,
        "display_text",
        4 * 1024,
        NULL,
        1,
        &textTaskHandle,
        0
    );
}