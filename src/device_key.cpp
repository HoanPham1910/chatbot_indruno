#include <Arduino.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include "device_key.h"


//  * File khai báo các hàm quản lý Device Key.
String deviceKey = "";

static const char* NVS_NAMESPACE = "device";
static const char* NVS_KEY       = "key";

static String parseJsonString(const String& json, const char* key) {
    String search = String("\"") + key + "\":\"";
    int start = json.indexOf(search);
    if (start < 0) return "";

    start += search.length();

    int end = json.indexOf("\"", start);
    if (end < 0) return "";

    return json.substring(start, end);
}

bool loadDeviceKeyFromFlash() {
    Preferences prefs;

    if (!prefs.begin(NVS_NAMESPACE, true)) {
        Serial.println("[DEVICE] NVS open readonly failed");
        return false;
    }

    deviceKey = prefs.getString(NVS_KEY, "");
    prefs.end();

    if (deviceKey.length() == 0) {
        Serial.println("[DEVICE] No key in flash");
        return false;
    }

    Serial.print("[DEVICE] Loaded key from flash: ");
    Serial.println(deviceKey);
    return true;
}
bool releaseDeviceKeyOnServer(const char* serverHost, uint16_t serverPort) {
    if (deviceKey.length() == 0) {
        Serial.println("[DEVICE] No device key to release");
        return false;
    }

    HTTPClient http;

    String url = "http://" + String(serverHost) + ":" + String(serverPort) + "/device/key/release";

    Serial.println("[DEVICE] Releasing device key on server...");
    Serial.println(url);

    http.begin(url);
    http.setTimeout(5000);
    http.addHeader("Content-Type", "application/json");

    String body = "{\"device_key\":\"" + deviceKey + "\"}";

    int code = http.POST(body);

    String resp = http.getString();
    http.end();

    Serial.printf("[DEVICE] release server code=%d\n", code);
    Serial.println("[DEVICE] release response:");
    Serial.println(resp);

    if (code == 200) {
        Serial.println("[DEVICE] Server released key OK");
        return true;
    }

    Serial.println("[DEVICE] Server release key failed");
    return false;
}

bool clearDeviceKeyFull(const char* serverHost, uint16_t serverPort) {
    if (deviceKey.length() == 0) {
        loadDeviceKeyFromFlash();
    }

    if (deviceKey.length() == 0) {
        Serial.println("[DEVICE] No key found, only clearing flash");
        return clearDeviceKeyFromFlash();
    }

    bool serverOk = releaseDeviceKeyOnServer(serverHost, serverPort);

    if (!serverOk) {
        Serial.println("[DEVICE] WARNING: server release failed");
        Serial.println("[DEVICE] Flash will NOT be cleared to avoid losing sync");
        return false;
    }

    return clearDeviceKeyFromFlash();
}
bool saveDeviceKeyToFlash(const String& key) {
    Preferences prefs;

    if (!prefs.begin(NVS_NAMESPACE, false)) {
        Serial.println("[DEVICE] NVS open write failed");
        return false;
    }

    size_t written = prefs.putString(NVS_KEY, key);
    prefs.end();

    if (written == 0) {
        Serial.println("[DEVICE] Save key failed");
        return false;
    }

    Serial.println("[DEVICE] Saved key to flash");
    return true;
}

bool clearDeviceKeyFromFlash() {
    Preferences prefs;

    if (!prefs.begin(NVS_NAMESPACE, false)) {
        Serial.println("[DEVICE] NVS open clear failed");
        return false;
    }

    bool ok = prefs.remove(NVS_KEY);
    prefs.end();

    deviceKey = "";

    Serial.println(ok ? "[DEVICE] Key cleared" : "[DEVICE] Clear key failed");
    return ok;
}

bool fetchDeviceKey(const char* serverHost, uint16_t serverPort) {
    HTTPClient http;

    String url = "http://" + String(serverHost) + ":" + String(serverPort) + "/device/key/claim";

    Serial.println("[DEVICE] Getting device key...");
    Serial.println(url);

    http.begin(url);
    http.setTimeout(5000);

    int code = http.GET();

    if (code != 200) {
        Serial.printf("[DEVICE] get key failed, code=%d\n", code);
        http.end();
        return false;
    }

    String resp = http.getString();
    http.end();

    Serial.println("[DEVICE] response:");
    Serial.println(resp);

    String key = parseJsonString(resp, "device_key");

    if (key.length() == 0) {
        Serial.println("[DEVICE] device_key empty");
        return false;
    }

    deviceKey = key;

    Serial.print("[DEVICE] device_key=");
    Serial.println(deviceKey);

    saveDeviceKeyToFlash(deviceKey);

    return true;
}

bool initDeviceKey(const char* serverHost, uint16_t serverPort) {
    if (loadDeviceKeyFromFlash()) {
        return true;
    }

    Serial.println("[DEVICE] Flash empty, fetching from server...");
    return fetchDeviceKey(serverHost, serverPort);
}

bool checkDeviceCommand(const char* serverHost, uint16_t serverPort)
{
    if (deviceKey.length() == 0)
        return false;

    HTTPClient http;

    String url =
        "http://" +
        String(serverHost) +
        ":" +
        String(serverPort) +
        "/device/cmd?device_key=" +
        deviceKey;

    http.begin(url);
    http.setTimeout(3000);

    int code = http.GET();

    if (code != 200)
    {
        http.end();
        return false;
    }

    String resp = http.getString();

    http.end();

    Serial.println("[DEVICE CMD]");
    Serial.println(resp);

    String cmd = parseJsonString(resp, "cmd");

    if (cmd == "q")
    {
        Serial.println("[DEVICE] Received unlink command");

        bool ok = clearDeviceKeyFull(
            serverHost,
            serverPort
        );

        if (ok)
        {
            Serial.println("[DEVICE] Unlink success");
            delay(1000);
            ESP.restart();
        }
    }

    return true;
}


