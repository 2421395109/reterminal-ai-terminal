#include "wifi_manager.h"
#include "secrets.h"

bool WiFiManager::begin() {
    Serial.println("[WiFi] Starting...");
    WiFi.mode(WIFI_STA);

    // Dev stage: use hardcoded credentials from secrets.h first
    if (WIFI_SSID[0] != '\0') {
        Serial.printf("[WiFi] Using secrets.h credentials: %s\n", WIFI_SSID);
        WiFi.begin(WIFI_SSID, WIFI_PASS);
        unsigned long start = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - start < 30000) {
            delay(500);
            Serial.print(".");
        }
        Serial.println();
        if (isConnected()) {
            Serial.printf("[WiFi] Connected! IP: %s\n", WiFi.localIP().toString().c_str());
            return true;
        }
        Serial.println("[WiFi] secrets.h connection failed");
    }

    // Fallback: saved Preferences credentials
    if (connectSaved()) {
        return true;
    }

    startSmartConfig();
    return isConnected();
}

bool WiFiManager::connectSaved() {
    prefs.begin("wifi", true);
    String ssid = prefs.getString("ssid", "");
    String pass = prefs.getString("password", "");
    prefs.end();

    if (ssid.length() == 0) {
        Serial.println("[WiFi] No saved credentials");
        return false;
    }

    Serial.printf("[WiFi] Connecting to %s...\n", ssid.c_str());
    WiFi.begin(ssid.c_str(), pass.c_str());

    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 30000) {
        delay(500);
        Serial.print(".");
    }
    Serial.println();

    if (isConnected()) {
        Serial.printf("[WiFi] Connected! IP: %s\n", WiFi.localIP().toString().c_str());
        return true;
    }

    Serial.println("[WiFi] Connection failed, falling back to SmartConfig");
    return false;
}

void WiFiManager::startSmartConfig() {
    Serial.println("[WiFi] Entering SmartConfig mode...");
    Serial.println("[WiFi] Use ESPTouch app to configure");

    WiFi.beginSmartConfig();

    unsigned long start = millis();
    while (!WiFi.smartConfigDone() && millis() - start < 120000) {
        delay(500);
    }

    if (WiFi.smartConfigDone()) {
        Serial.println("[WiFi] SmartConfig received credentials");
        start = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - start < 30000) {
            delay(500);
        }

        if (isConnected()) {
            prefs.begin("wifi", false);
            prefs.putString("ssid", WiFi.SSID());
            prefs.putString("password", WiFi.psk());
            prefs.end();
            Serial.printf("[WiFi] SmartConfig done! IP: %s\n", WiFi.localIP().toString().c_str());
        }
    } else {
        Serial.println("[WiFi] SmartConfig timed out");
    }
}

bool WiFiManager::isConnected() {
    return WiFi.status() == WL_CONNECTED;
}

String WiFiManager::getIP() {
    return WiFi.localIP().toString();
}