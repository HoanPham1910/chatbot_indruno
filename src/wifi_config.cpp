#include "wifi_config.h"

#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <SPIFFS.h>
#include <HTTPClient.h>
#include "voice_player.h"
#include "display_task.h"
#include "timer_ntp.h"

// =========================================================
// WiFi NVS config
// =========================================================
static const char* WIFI_NAMESPACE = "wifi_cfg";
static const char* WIFI_SSID_KEY  = "ssid";
static const char* WIFI_PASS_KEY  = "pass";
volatile int wifiBars = 0;

// =========================================================
// AP config
// =========================================================
static const char* AP_SSID = "ESP_CHATBOT_SETUP";
static const char* AP_PASS = "12345678";

static IPAddress apIP(192, 168, 4, 1);
static IPAddress gateway(192, 168, 4, 1);
static IPAddress subnet(255, 255, 255, 0);

// =========================================================
// Server
// =========================================================
static WebServer server(80);
static DNSServer dnsServer;

static bool spiffsReady = false;
static bool networkMonitorStarted = false;

// =========================================================
// Fallback HTML nếu SPIFFS lỗi
// =========================================================
static const char* fallbackIndexPage() {
    return R"rawliteral(
<!DOCTYPE html>
<html>
<head>
    <meta charset="UTF-8">
    <title>ESP32 WiFi Config</title>
    <meta name="viewport" content="width=device-width, initial-scale=1">
    <style>
        body {
            font-family: Arial, sans-serif;
            background: #f3f4f6;
            display: flex;
            justify-content: center;
            align-items: center;
            min-height: 100vh;
            margin: 0;
        }

        .card {
            background: white;
            padding: 24px;
            border-radius: 16px;
            width: 90%;
            max-width: 420px;
            box-shadow: 0 8px 30px rgba(0,0,0,0.12);
        }

        h1 {
            font-size: 22px;
            margin-bottom: 16px;
            text-align: center;
        }

        label {
            display: block;
            margin-top: 12px;
            font-weight: bold;
        }

        input {
            width: 100%;
            padding: 12px;
            margin-top: 6px;
            border: 1px solid #ccc;
            border-radius: 8px;
            box-sizing: border-box;
        }

        button {
            width: 100%;
            margin-top: 20px;
            padding: 12px;
            border: none;
            border-radius: 8px;
            background: #2563eb;
            color: white;
            font-size: 16px;
            cursor: pointer;
        }

        #status {
            margin-top: 14px;
            text-align: center;
            color: #374151;
        }
    </style>
</head>
<body>
    <div class="card">
        <h1>Cấu hình WiFi ESP32</h1>

        <label>SSID</label>
        <input id="ssid" placeholder="Nhập tên WiFi">

        <label>Mật khẩu</label>
        <input id="password" type="password" placeholder="Nhập mật khẩu WiFi">

        <button onclick="saveWifi()">Lưu WiFi</button>

        <p id="status"></p>
    </div>

    <script>
        async function saveWifi() {
            const ssid = document.getElementById("ssid").value;
            const password = document.getElementById("password").value;

            document.getElementById("status").innerText = "Đang lưu...";

            const res = await fetch("/wifi/save", {
                method: "POST",
                headers: {"Content-Type": "application/json"},
                body: JSON.stringify({ssid, password})
            });

            const data = await res.json();
            document.getElementById("status").innerText = data.message;
        }
    </script>
</body>
</html>
)rawliteral";
}

static const char* savedPage() {
    return R"rawliteral(
<!DOCTYPE html>
<html>
<head>
    <meta charset="UTF-8">
    <title>Đã lưu WiFi</title>
    <meta name="viewport" content="width=device-width, initial-scale=1">
    <style>
        body {
            margin: 0;
            min-height: 100vh;
            font-family: Arial, sans-serif;
            background: linear-gradient(135deg, #eef2ff, #f8fafc);
            display: flex;
            align-items: center;
            justify-content: center;
            color: #111827;
            padding: 20px;
        }

        .card {
            max-width: 420px;
            background: #fff;
            padding: 28px;
            border-radius: 20px;
            box-shadow: 0 18px 50px rgba(15,23,42,.14);
            text-align: center;
        }

        h1 {
            font-size: 24px;
            margin-bottom: 10px;
        }

        p {
            color: #6b7280;
            line-height: 1.5;
        }
    </style>
</head>
<body>
    <div class="card">
        <h1>Đã lưu WiFi</h1>
        <p>ESP32 sẽ khởi động lại và kết nối vào WiFi vừa nhập.</p>
    </div>
</body>
</html>
)rawliteral";
}

// =========================================================
// Gửi file từ SPIFFS
// =========================================================
static void sendFileFromSPIFFS(const char* path, const char* contentType) {
    if (!spiffsReady) {
        if (strcmp(path, "/index.html") == 0 || strcmp(path, "/") == 0) {
            server.send(200, "text/html", fallbackIndexPage());
            return;
        }

        server.send(404, "text/plain", "SPIFFS not ready");
        return;
    }

    if (!SPIFFS.exists(path)) {
        Serial.print("[SPIFFS] File not found: ");
        Serial.println(path);

        if (strcmp(path, "/index.html") == 0 || strcmp(path, "/") == 0) {
            server.send(200, "text/html", fallbackIndexPage());
            return;
        }

        server.send(404, "text/plain", "File not found");
        return;
    }

    File file = SPIFFS.open(path, "r");

    if (!file) {
        Serial.print("[SPIFFS] Open failed: ");
        Serial.println(path);

        server.send(500, "text/plain", "Open file failed");
        return;
    }

    server.streamFile(file, contentType);
    file.close();
}

// =========================================================
// Parse JSON string đơn giản
// =========================================================
static String parseJsonStringValue(const String& json, const char* key) {
    String search = String("\"") + key + "\":";
    int pos = json.indexOf(search);

    if (pos < 0) {
        return "";
    }

    pos += search.length();

    while (pos < json.length() && (json[pos] == ' ' || json[pos] == '\t')) {
        pos++;
    }

    if (pos >= json.length() || json[pos] != '"') {
        return "";
    }

    pos++;

    String value = "";

    while (pos < json.length()) {
        char c = json[pos];

        if (c == '\\' && pos + 1 < json.length()) {
            value += json[pos + 1];
            pos += 2;
            continue;
        }

        if (c == '"') {
            break;
        }

        value += c;
        pos++;
    }

    return value;
}

// =========================================================
// Escape JSON
// =========================================================
static String jsonEscape(const String& s) {
    String out = "";

    for (size_t i = 0; i < s.length(); i++) {
        char c = s[i];

        if (c == '"') {
            out += "\\\"";
        } else if (c == '\\') {
            out += "\\\\";
        } else {
            out += c;
        }
    }

    return out;
}

// =========================================================
// Lưu WiFi vào NVS flash
// =========================================================
static bool saveWiFiToFlash(const String& ssid, const String& pass) {
    Preferences prefs;

    if (!prefs.begin(WIFI_NAMESPACE, false)) {
        Serial.println("[WIFI CFG] Preferences open failed");
        return false;
    }

    prefs.putString(WIFI_SSID_KEY, ssid);
    prefs.putString(WIFI_PASS_KEY, pass);

    prefs.end();

    Serial.println("[WIFI CFG] Saved WiFi config");
    return true;
}

// =========================================================
// Đọc WiFi từ NVS flash
// =========================================================
static bool loadWiFiFromFlash(String& ssid, String& pass) {
    Preferences prefs;

    if (!prefs.begin(WIFI_NAMESPACE, false)) {
        Serial.println("[WIFI CFG] Preferences open failed");
        return false;
    }

    ssid = prefs.getString(WIFI_SSID_KEY, "");
    pass = prefs.getString(WIFI_PASS_KEY, "");

    prefs.end();

    return ssid.length() > 0;
}
static void printNetworkInfo() {

    int rssi = WiFi.RSSI();
    wifiBars  = getWifiBars(rssi);
    Serial.println("========== NETWORK INFO ==========");

    Serial.print("[NET] RSSI: ");
    Serial.print(rssi);  
    Serial.println(" dBm"); 

    Serial.print("[NET] Bars: ");
    Serial.println(wifiBars);
    Serial.println("==================================");
}

// =========================================================
// Public: lấy SSID đã lưu
// =========================================================
String getSavedSSID() {
    String ssid, pass;
    loadWiFiFromFlash(ssid, pass);
    return ssid;
}
int getWifiBars(int rssi) {
    if (rssi >= -35) {
        return 3;
    } else if (rssi >= -50) {
        return 2;
    } else if (rssi >= -70) {
        return 1;
    } else {
        return 0;
    }
}
// =========================================================
// Public: xóa WiFi đã lưu
// =========================================================
void clearWiFiConfig() {
    Preferences prefs;

    if (!prefs.begin(WIFI_NAMESPACE, false)) {
        Serial.println("[WIFI CFG] Preferences open clear failed");
        return;
    }

    prefs.clear();
    prefs.end();

    Serial.println("[WIFI CFG] WiFi config cleared");
}
void TaskNetworkMonitor(void* param) {
    int lastBars = -1;
    bool lastConnected = false;

    while (true) {
        bool connected = (WiFi.status() == WL_CONNECTED);

        if (connected) {
            int rssi = WiFi.RSSI();
            int bars = getWifiBars(rssi);

            wifiBars = bars;

            Serial.print("[NET] RSSI: ");
            Serial.print(rssi);
            Serial.print(" dBm | Bars: ");
            Serial.println(wifiBars);

            if (bars != lastBars || connected != lastConnected) {
                displaySetWifiIcon(true, true);

                lastBars = bars;
                lastConnected = connected;
            }
        } else {
            wifiBars = 0;

            Serial.println("[NET] WiFi disconnected");

            if (lastBars != 0 || lastConnected != false) {
                displaySetWifiIcon(true, false);

                lastBars = 0;
                lastConnected = false;
            }
        }

        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

// =========================================================
// Thử kết nối WiFi đã lưu
// =========================================================
static bool connectSavedWiFi(uint32_t timeoutMs = 15000) {
    String ssid, pass;

    if (!loadWiFiFromFlash(ssid, pass)) {
        Serial.println("[WIFI CFG] No saved WiFi");

        setText("Chưa có WiFi", "Đang mở cấu hình", AP_SSID);

        delay(1000);
        return false;
    }

    Serial.print("[WIFI] Connecting to saved SSID: ");
    Serial.println(ssid);

    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid.c_str(), pass.c_str());

    displaySetWifiIcon(true, false);
    setText("Đang kết nối WiFi", ssid.c_str(), "...");

    uint32_t start = millis();

    while (WiFi.status() != WL_CONNECTED && millis() - start < timeoutMs) {
        Serial.print(".");
        delay(500);
    }

    Serial.println();

    if (WiFi.status() == WL_CONNECTED) {
        String ip = WiFi.localIP().toString();

        Serial.println("[WIFI] Connected");
        Serial.print("[WIFI] IP: ");
        Serial.println(ip);
        initTime();
        setText("WiFi đã kết nối", ssid.c_str(), ip.c_str());

        wifiBars = getWifiBars(WiFi.RSSI());
        displaySetWifiIcon(true, true);

        // startNetworkMonitorTask();

        delay(800);
        return true;
    }


    Serial.printf("[WIFI] Connect failed, status=%d\n", WiFi.status());

    setText("Kết nối thất bại", "Vui lòng thử lại WiFi", ssid.c_str());

    delay(1000);

    WiFi.disconnect(true);
    delay(500);

    return false;
}

// =========================================================
// Mở AP và WebServer config WiFi
// =========================================================
static void startConfigPortal() {
    Serial.println("[WIFI CFG] Starting config portal...");

    setText("Cấu hình WiFi", "Đang mở AP...", "");

    // Không dùng SPIFFS.begin(true), tránh format mất file voice/html/css
    spiffsReady = SPIFFS.begin(false);

    if (!spiffsReady) {
        Serial.println("[SPIFFS] Mount failed");
        setText("SPIFFS lỗi", "Vẫn mở WiFi config", "");
        delay(700);
    } else {
        Serial.println("[SPIFFS] Mounted OK");
    }

    // Phát voice trước khi mở AP/WebServer để tránh nặng RAM
    Serial.println("[VOICE] Play wifi config voice before portal");
    playWifiConfigVoice();
    Serial.println("[VOICE] Voice done, now start portal");

    // Mở AP
    WiFi.mode(WIFI_AP);
    WiFi.softAPConfig(apIP, gateway, subnet);

    bool apOk = WiFi.softAP(AP_SSID, AP_PASS);

    delay(500);

    String realApIp = WiFi.softAPIP().toString();

    if (apOk) {
        displaySetWifiIcon(true, false);
        setText("Cấu hình WiFi", AP_SSID, realApIp.c_str());
    } else {
        setText("Lỗi mở AP", AP_SSID, "");
    }

    Serial.println("[WIFI CFG] AP started");
    Serial.print("[WIFI CFG] SSID: ");
    Serial.println(AP_SSID);
    Serial.print("[WIFI CFG] PASS: ");
    Serial.println(AP_PASS);
    Serial.print("[WIFI CFG] IP: ");
    Serial.println(realApIp);

    // DNS captive portal
    dnsServer.start(53, "*", apIP);

    // Route trang chính
    server.on("/", HTTP_GET, []() {
        sendFileFromSPIFFS("/index.html", "text/html");
    });

    server.on("/index.html", HTTP_GET, []() {
        sendFileFromSPIFFS("/index.html", "text/html");
    });

    server.on("/style.css", HTTP_GET, []() {
        sendFileFromSPIFFS("/style.css", "text/css");
    });

    server.on("/wifi/get", HTTP_GET, []() {
        String ssid, pass;
        loadWiFiFromFlash(ssid, pass);

        String json = "{";
        json += "\"ssid\":\"" + jsonEscape(ssid) + "\"";
        json += "}";

        server.send(200, "application/json", json);
    });

    server.on("/wifi/save", HTTP_POST, []() {
        String body = "";

        if (server.hasArg("plain")) {
            body = server.arg("plain");
        }

        Serial.println("[WIFI CFG] /wifi/save body:");
        Serial.println(body);

        String ssid = parseJsonStringValue(body, "ssid");
        String password = parseJsonStringValue(body, "password");

        ssid.trim();

        if (ssid.length() == 0) {
            server.send(
                400,
                "application/json",
                "{\"success\":false,\"message\":\"SSID không được để trống\"}"
            );
            return;
        }

        bool ok = saveWiFiToFlash(ssid, password);

        if (!ok) {
            server.send(
                500,
                "application/json",
                "{\"success\":false,\"message\":\"Không thể lưu WiFi vào flash\"}"
            );
            return;
        }

        setText("Đã lưu WiFi", "ESP32 khởi động lại", ssid.c_str());

        server.send(
            200,
            "application/json",
            "{\"success\":true,\"message\":\"Đã lưu WiFi, ESP32 sẽ khởi động lại\"}"
        );

        delay(2500);
        ESP.restart();
    });

    server.on("/saved", HTTP_GET, []() {
        server.send(200, "text/html", savedPage());
    });

    // Captive portal: mọi URL lạ đều quay về /
    server.onNotFound([]() {
        server.sendHeader("Location", "/", true);
        server.send(302, "text/plain", "");
    });

    server.begin();

    Serial.println("[WIFI CFG] Web server started");
    Serial.print("[WIFI CFG] Open browser: http://");
    Serial.println(realApIp);

    while (true) {
        dnsServer.processNextRequest();
        server.handleClient();
        delay(2);
    }
}

// =========================================================
// Public function
// =========================================================
bool initWiFiConfig() {
    if (connectSavedWiFi()) {
        return true;
    }

    startConfigPortal();

    return false;
}

void startNetworkMonitorTask() {
    if (networkMonitorStarted) {
        Serial.println("[WIFI RSSI] Monitor already started");
        return;
    }

    networkMonitorStarted = true;

    xTaskCreatePinnedToCore(
        TaskNetworkMonitor,
        "TaskNetworkMonitor",
        4096,
        NULL,
        1,
        NULL,
        0
    );

    Serial.println("[WIFI RSSI] Monitor started");
}