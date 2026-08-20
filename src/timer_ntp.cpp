#include "timer_ntp.h"
#include <Arduino.h>
#include <time.h>
#include "esp_sntp.h"

const char* ntpServer = "pool.ntp.org";
const long gmtOffset_sec = 7 * 3600;
const int daylightOffset_sec = 0;

static volatile bool ntpSynced = false;

static void ntpSyncCallback(struct timeval* tv) {
    ntpSynced = true;
    Serial.printf("[NTP] Callback! epoch: %lu\n", (unsigned long)tv->tv_sec);
}

void initTime()
{
    ntpSynced = false;
    sntp_set_time_sync_notification_cb(ntpSyncCallback);

    vTaskDelay(pdMS_TO_TICKS(1000));
    configTime(gmtOffset_sec, daylightOffset_sec,
        "216.239.35.0",   // time.google.com IP — bypass DNS
        "129.6.15.28"     // time.nist.gov IP
    );

    // Chờ callback hoặc timeout 30s
    for (int i = 0; i < 30 && !ntpSynced; i++) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        Serial.printf("[NTP] Waiting %d/30 | epoch: %lu\n", i + 1, (unsigned long)time(nullptr));
    }

    if (ntpSynced)
        Serial.println("[NTP] Time synced");
    else
        Serial.println("[NTP] Sync failed");
}

String getClockText()
{
    struct tm timeinfo;
    if (!getLocalTime(&timeinfo))
        return "--:--";

    char buf[16];
    strftime(buf, sizeof(buf), "%H:%M", &timeinfo);
    return String(buf);
}