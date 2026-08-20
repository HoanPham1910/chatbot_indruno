#include "ota.h"

#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <HTTPClient.h>
#include <Update.h>

#include "config.h"
#include "device_key.h"
#include "display_task.h"

// =====================================================
// MQTT / EMQX CONFIG
// =====================================================
#define OTA_MQTT_HOST      "192.168.1.39"
#define OTA_MQTT_PORT      1883
#define OTA_TOPIC_PREFIX   "esp32/update/"

// =====================================================
// OTA CONFIG 
// =====================================================
#define OTA_TASK_STACK_SIZE       8192
#define OTA_MQTT_BUFFER_SIZE      1024
#define OTA_HTTP_TIMEOUT_MS       30000
#define OTA_STATUS_TIMEOUT_MS     3000
#define OTA_CHUNK_SIZE            4096
#define OTA_PROGRESS_STEP         5
#define OTA_NO_DATA_TIMEOUT_MS    15000

// =====================================================
// MQTT CLIENT
// =====================================================
static WiFiClient otaMqttWifiClient;
static PubSubClient otaMqttClient(otaMqttWifiClient);

static TaskHandle_t s_otaTaskHandle = NULL;
static String s_otaTopic = "";

// =====================================================
// TASK HANDLES FROM main.cpp
// =====================================================
extern TaskHandle_t hDisplay;
extern TaskHandle_t hRecord;
extern TaskHandle_t hUpload;
extern TaskHandle_t hButton;
extern TaskHandle_t hI2S;
extern TaskHandle_t hWS;
extern TaskHandle_t hReminder;
extern TaskHandle_t hNetwork;
extern TaskHandle_t hDeviceCmd;
extern TaskHandle_t hHeartbeat;
extern TaskHandle_t hRGB;
extern TaskHandle_t hWWFeed;
extern TaskHandle_t hWWFetch;

// =====================================================
// FUNCTION DECLARE
// =====================================================
static void otaTask(void* pv);
static void connectOTAMQTT();
static void mqttOTACallback(char* topic, byte* payload, unsigned int length);
static void performOTA(const String& url);

static void suspendTaskSafe(TaskHandle_t handle, const char* name);
static void suspendAllAppTasksForOTA();

static void reportOTAStatus(const char* status, int progress, const String& message);
static void failAndRestart(const char* logMessage, int progress, const String& userMessage);

// =====================================================
// START OTA TASK
// =====================================================
void startOTATask()
{
    if (s_otaTaskHandle != NULL)
    {
        Serial.println("[OTA] Task already started");
        return;
    }

    if (deviceKey.length() == 0)
    {
        Serial.println("[OTA] Device key empty, cannot start OTA task");
        return;
    }

    deviceKey.trim();
    deviceKey.toUpperCase();

    s_otaTopic = String(OTA_TOPIC_PREFIX) + deviceKey;

    otaMqttClient.setServer(OTA_MQTT_HOST, OTA_MQTT_PORT);
    otaMqttClient.setCallback(mqttOTACallback);
    otaMqttClient.setBufferSize(OTA_MQTT_BUFFER_SIZE);
    otaMqttClient.setSocketTimeout(2);

    xTaskCreate(
        otaTask,
        "ota_mqtt",
        OTA_TASK_STACK_SIZE,
        NULL,
        1,
        &s_otaTaskHandle
    );

    Serial.println("[OTA] OTA task started");
    Serial.print("[OTA] Device key: ");
    Serial.println(deviceKey);
    Serial.print("[OTA] OTA topic : ");
    Serial.println(s_otaTopic);
}

// =====================================================
// OTA MQTT TASK
// =====================================================
static void otaTask(void* pv)
{
    uint32_t lastReconnect = 0;

    while (true)
    {
        if (WiFi.status() == WL_CONNECTED)
        {
            if (!otaMqttClient.connected())
            {
                uint32_t now = millis();

                if (now - lastReconnect > 5000)
                {
                    lastReconnect = now;
                    connectOTAMQTT();
                }
            }
            else
            {
                otaMqttClient.loop();

                static uint32_t lastPrint = 0;

                if(millis() - lastPrint > 10000)
                {
                    lastPrint = millis();

                    Serial.print("[OTA MQTT] Connected to ");
                    Serial.print(OTA_MQTT_HOST);
                    Serial.print(":");
                    Serial.println(OTA_MQTT_PORT);
                }
            }
        }

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

// =====================================================
// CONNECT MQTT
// Không dùng while blocking để tránh WDT
// =====================================================
static void connectOTAMQTT()
{
    if (WiFi.status() != WL_CONNECTED)
    {
        return;
    }

    if (otaMqttClient.connected())
    {
        return;
    }

    Serial.print("[OTA MQTT] Connecting EMQX... ");

    String clientId = "ESP32-OTA-" + deviceKey;

    if (otaMqttClient.connect(clientId.c_str()))
    {
        Serial.println("OK");

        otaMqttClient.subscribe(s_otaTopic.c_str(), 1);

        Serial.print("[OTA MQTT] Subscribed: ");
        Serial.println(s_otaTopic);
    }
    else
    {
        Serial.print("Failed rc=");
        Serial.println(otaMqttClient.state());
    }
}

// =====================================================
// MQTT CALLBACK
// Payload là URL firmware
// =====================================================
static void mqttOTACallback(char* topic, byte* payload, unsigned int length)
{
    String message = "";

    for (unsigned int i = 0; i < length; i++)
    {
        message += (char)payload[i];
    }

    message.trim();

    Serial.println();
    Serial.println("========== OTA MQTT MESSAGE ==========");
    Serial.print("[OTA MQTT] Topic  : ");
    Serial.println(topic);
    Serial.print("[OTA MQTT] Payload: ");
    Serial.println(message);
    Serial.println("======================================");

    if (String(topic) != s_otaTopic)
    {
        Serial.println("[OTA] Topic mismatch, ignored");
        return;
    }

    if (!message.startsWith("http://") && !message.startsWith("https://"))
    {
        Serial.println("[OTA] Invalid firmware URL");
        return;
    }

    performOTA(message);
}

// =====================================================
// PERFORM OTA
// =====================================================
static void performOTA(const String& url)
{
    Serial.println();
    Serial.println("========== START OTA ==========");

    displaySetText("Đang cập nhật", "Firmware mới", "Vui lòng chờ...");
    reportOTAStatus("starting", 0, "Bắt đầu cập nhật firmware");

    vTaskDelay(pdMS_TO_TICKS(500));

    // Ngắt task app để tránh tranh CPU/RAM/WiFi/Flash
    suspendAllAppTasksForOTA();

    // Ngắt MQTT trước khi tải firmware
    otaMqttClient.disconnect();
    vTaskDelay(pdMS_TO_TICKS(500));

    if (WiFi.status() != WL_CONNECTED)
    {
        failAndRestart("[OTA] WiFi not connected", 0, "WiFi mất kết nối");
    }

    Serial.print("[OTA] URL: ");
    Serial.println(url);

    HTTPClient http;
    WiFiClient otaHttpClient;

    if (!http.begin(otaHttpClient, url))
    {
        failAndRestart("[OTA] HTTP begin failed", 0, "Không mở được kết nối HTTP");
    }

    http.setTimeout(OTA_HTTP_TIMEOUT_MS);
    http.useHTTP10(true);

    int httpCode = http.GET();

    if (httpCode != HTTP_CODE_OK)
    {
        Serial.printf("[OTA] HTTP GET failed, code=%d\n", httpCode);
        http.end();
        failAndRestart("[OTA] HTTP GET failed", 0, "Tải firmware thất bại");
    }

    int contentLength = http.getSize();

    Serial.print("[OTA] Firmware size: ");
    Serial.println(contentLength);

    if (contentLength <= 0)
    {
        http.end();
        failAndRestart("[OTA] Invalid firmware size", 0, "Dung lượng firmware không hợp lệ");
    }

    if (!Update.begin(contentLength))
    {
        Serial.println("[OTA] Update.begin failed");
        Update.printError(Serial);

        http.end();
        failAndRestart("[OTA] Update.begin failed", 0, "Không tìm thấy phân vùng OTA hoặc firmware quá lớn");
    }

    WiFiClient* stream = http.getStreamPtr();

    uint8_t buffer[OTA_CHUNK_SIZE];

    size_t written = 0;
    int progress = 0;
    int lastReportedProgress = -1;

    uint32_t lastDataTime = millis();

    reportOTAStatus("downloading", 0, "Bắt đầu tải firmware");

    while (http.connected() && written < (size_t)contentLength)
    {
        size_t availableSize = stream->available();

        if (availableSize > 0)
        {
            int readSize = stream->readBytes(
                buffer,
                availableSize > sizeof(buffer) ? sizeof(buffer) : availableSize
            );

            if (readSize > 0)
            {
                lastDataTime = millis();

                size_t writeSize = Update.write(buffer, readSize);

                if (writeSize != (size_t)readSize)
                {
                    Serial.println("[OTA] Flash write failed");
                    Update.printError(Serial);

                    http.end();
                    failAndRestart("[OTA] Flash write failed", progress, "Ghi firmware vào flash bị lỗi");
                }

                written += writeSize;

                progress = (int)((written * 100ULL) / (size_t)contentLength);

                if (progress > 100)
                {
                    progress = 100;
                }

                // In log mỗi khi phần trăm thay đổi
                static int lastPrintedProgress = -1;

                if (progress != lastPrintedProgress)
                {
                    lastPrintedProgress = progress;

                    Serial.printf(
                        "[OTA] Progress: %d%% | %u/%d bytes\n",
                        progress,
                        (unsigned int)written,
                        contentLength
                    );
                }

                // Gửi lên web mỗi 5%
                if (
                    progress == 0 ||
                    progress == 100 ||
                    lastReportedProgress < 0 ||
                    progress >= lastReportedProgress + OTA_PROGRESS_STEP
                )
                {
                    lastReportedProgress = progress;

                    reportOTAStatus(
                        "downloading",
                        progress,
                        "Đang tải firmware, vui lòng không ngắt kết nối thiết bị"
                    );
                }
            }
        }
        else
        {
            if (millis() - lastDataTime > OTA_NO_DATA_TIMEOUT_MS)
            {
                http.end();
                failAndRestart("[OTA] Download timeout", progress, "Tải firmware bị timeout");
            }
        }

        vTaskDelay(pdMS_TO_TICKS(5));
    }

    Serial.print("[OTA] Written: ");
    Serial.println(written);

    if (written != (size_t)contentLength)
    {
        Serial.println("[OTA] Write size mismatch");
        Update.printError(Serial);

        http.end();
        failAndRestart("[OTA] Write size mismatch", progress, "Dung lượng ghi không khớp");
    }

    if (!Update.end())
    {
        Serial.println("[OTA] Update.end failed");
        Update.printError(Serial);

        http.end();
        failAndRestart("[OTA] Update.end failed", progress, "Kết thúc cập nhật bị lỗi");
    }

    if (!Update.isFinished())
    {
        Serial.println("[OTA] Update not finished");

        http.end();
        failAndRestart("[OTA] Update not finished", progress, "OTA chưa hoàn tất");
    }

    http.end();

    reportOTAStatus("success", 100, "Đã cập nhật thành công, thiết bị đang khởi động lại");

    Serial.println("[OTA] OTA SUCCESS");
    Serial.println("[OTA] Restarting...");
    Serial.println("================================");

    vTaskDelay(pdMS_TO_TICKS(1500));
    ESP.restart();
}

// =====================================================
// SUSPEND TASK SAFE
// =====================================================
static void suspendTaskSafe(TaskHandle_t handle, const char* name)
{
    if (handle == NULL)
    {
        Serial.print("[OTA] Skip NULL task: ");
        Serial.println(name);
        return;
    }

    if (handle == xTaskGetCurrentTaskHandle())
    {
        Serial.print("[OTA] Skip current task: ");
        Serial.println(name);
        return;
    }

    eTaskState state = eTaskGetState(handle);

    if (state == eDeleted)
    {
        Serial.print("[OTA] Skip deleted task: ");
        Serial.println(name);
        return;
    }

    vTaskSuspend(handle);

    Serial.print("[OTA] Suspended task: ");
    Serial.println(name);
}

// =====================================================
// SUSPEND ALL APP TASKS
// =====================================================
static void suspendAllAppTasksForOTA()
{
    Serial.println();
    Serial.println("========== OTA MODE: SUSPEND ALL APP TASKS ==========");

    suspendTaskSafe(hDisplay,   "display");
    suspendTaskSafe(hRecord,    "record");
    suspendTaskSafe(hUpload,    "upload");
    suspendTaskSafe(hButton,    "button");
    suspendTaskSafe(hI2S,       "i2s");
    suspendTaskSafe(hWS,        "websocket");
    suspendTaskSafe(hReminder,  "reminder");
    suspendTaskSafe(hDeviceCmd, "device_cmd");
    // suspendTaskSafe(hHeartbeat, "heartbeat");
    suspendTaskSafe(hRGB,       "rgb");
    // suspendTaskSafe(hNetwork,   "network_monitor");

    Serial.println("=====================================================");
    Serial.println();

    vTaskDelay(pdMS_TO_TICKS(300));
}

// =====================================================
// REPORT OTA STATUS TO SERVER
// =====================================================
static void reportOTAStatus(const char* status, int progress, const String& message)
{
    if (WiFi.status() != WL_CONNECTED)
    {
        return;
    }

    HTTPClient http;

    String url = "http://" + String(SERVER_HOST) + ":" + String(SERVER_PORT) + "/api/firmware/status";

    http.begin(url);
    http.setTimeout(OTA_STATUS_TIMEOUT_MS);
    http.addHeader("Content-Type", "application/json");

    String body = "{";
    body += "\"device_key\":\"" + deviceKey + "\",";
    body += "\"status\":\"" + String(status) + "\",";
    body += "\"progress\":" + String(progress) + ",";
    body += "\"message\":\"" + message + "\"";
    body += "}";

    int code = http.POST(body);

    Serial.print("[OTA STATUS] ");
    Serial.print(status);
    Serial.print(" ");
    Serial.print(progress);
    Serial.print("% | HTTP ");
    Serial.println(code);

    http.end();
}

// =====================================================
// FAIL AND RESTART
// =====================================================
static void failAndRestart(const char* logMessage, int progress, const String& userMessage)
{
    Serial.println(logMessage);

    reportOTAStatus("failed", progress, userMessage);

    vTaskDelay(pdMS_TO_TICKS(1000));
    ESP.restart();
}
// này của trạng thái online - offline để ké tại có thư viện HTTP
void sendHeartbeat(const char* host, int port)
{
    if (!WiFi.isConnected())
    {
        return;
    }

    HTTPClient http;

    String url =
        String("http://") +
        host +
        ":" +
        String(port) +
        "/api/device/heartbeat";

    http.begin(url);

    http.addHeader(
        "Content-Type",
        "application/json"
    );

    String payload =
        "{\"device_key\":\"" +
        String(deviceKey) +
        "\"}";

    int code = http.POST(payload);

    if (code != 200)
    {
        Serial.printf("[HEARTBEAT] Failed code=%d\n", code);
    }

    http.end();
}