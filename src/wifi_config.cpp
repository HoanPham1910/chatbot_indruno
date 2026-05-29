#include "wifi_config.h"

#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <SPIFFS.h>

#include "utils.h"
#include "voice_player.h"

static const char* WIFI_NAMESPACE = "wifi_cfg";
static const char* WIFI_SSID_KEY  = "ssid";
static const char* WIFI_PASS_KEY  = "pass";

static const char* AP_SSID = "ESP_CHATBOT_SETUP";
static const char* AP_PASS = "12345678";

static IPAddress apIP(192, 168, 4, 1);
static IPAddress gateway(192, 168, 4, 1);
static IPAddress subnet(255, 255, 255, 0);

static WebServer server(80);
static DNSServer dnsServer;


// =========================================================
// Gửi file từ SPIFFS
// =========================================================
static void sendFileFromSPIFFS(const char* path, const char* contentType) {
    if (!SPIFFS.exists(path)) {
        Serial.print("[SPIFFS] File not found: ");
        Serial.println(path);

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


String getSavedSSID() {
    String ssid, pass;
    loadWiFiFromFlash(ssid, pass);
    return ssid;
}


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


// =========================================================
// Thử kết nối WiFi đã lưu
// =========================================================
static bool connectSavedWiFi(uint32_t timeoutMs = 15000) {
    String ssid, pass;

    if (!loadWiFiFromFlash(ssid, pass)) {
        Serial.println("[WIFI CFG] No saved WiFi");
        return false;
    }

    Serial.print("[WIFI] Connecting to saved SSID: ");
    Serial.println(ssid);

    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid.c_str(), pass.c_str());

    uint32_t start = millis();

    while (WiFi.status() != WL_CONNECTED && millis() - start < timeoutMs) {
        Serial.print(".");
        delay(500);
    }

    Serial.println();

    if (WiFi.status() == WL_CONNECTED) {
        Serial.println("[WIFI] Connected");
        Serial.print("[WIFI] IP: ");
        Serial.println(WiFi.localIP());
        return true;
    }

    Serial.printf("[WIFI] Connect failed, status=%d\n", WiFi.status());

    WiFi.disconnect(true);
    delay(500);

    return false;
}


// =========================================================
// Trang báo sau khi lưu WiFi
// =========================================================
static String savedPage() {
    return R"rawliteral(
<!DOCTYPE html>
<html lang="vi">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>Đã lưu WiFi</title>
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
// Mở AP và phát trang config từ SPIFFS
// Voice phát XONG rồi mới mở AP/WebServer
// =========================================================
static void startConfigPortal() {
    Serial.println("[WIFI CFG] Starting config portal...");

    // Không dùng SPIFFS.begin(true), tránh format mất file voice/html/css
    if (!SPIFFS.begin(false)) {
        Serial.println("[SPIFFS] Mount failed");
    } else {
        Serial.println("[SPIFFS] Mounted OK");
    }

    // =====================================================
    // Phát voice trước khi mở AP/WebServer để tránh nặng RAM
    // =====================================================
    Serial.println("[VOICE] Play wifi config voice before portal");
    playWifiConfigVoice();
    Serial.println("[VOICE] Voice done, now start portal");

    // =====================================================
    // Sau khi phát xong mới mở AP
    // =====================================================
    WiFi.mode(WIFI_AP);
    WiFi.softAPConfig(apIP, gateway, subnet);
    WiFi.softAP(AP_SSID, AP_PASS);

    delay(500);

    Serial.println("[WIFI CFG] AP started");
    Serial.print("[WIFI CFG] SSID: ");
    Serial.println(AP_SSID);
    Serial.print("[WIFI CFG] PASS: ");
    Serial.println(AP_PASS);
    Serial.print("[WIFI CFG] IP: ");
    Serial.println(WiFi.softAPIP());

    // =====================================================
    // Sau khi AP lên mới mở DNS
    // =====================================================
    dnsServer.start(53, "*", apIP);

    // =====================================================
    // Route trang chính
    // =====================================================
    server.on("/", HTTP_GET, []() {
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

        server.send(
            200,
            "application/json",
            "{\"success\":true,\"message\":\"Đã lưu WiFi, ESP32 sẽ khởi động lại\"}"
        );

        delay(2500);
        ESP.restart();
    });

    // Trang báo sau khi lưu WiFi, nếu sau này bạn muốn gọi riêng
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
    Serial.println(WiFi.softAPIP());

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