#pragma once
#include <WiFi.h>
#include <WiFiClient.h>
#include <HTTPClient.h>
#include <Arduino.h>

class HermesClient {
public:
    bool begin(const char* serverUrl);
    bool postAudio(const uint8_t* data, size_t len, String& reply, String& ttsUrl);
    bool getTTSData(const char* url, uint8_t* buffer, size_t* len);
    bool postTelemetry(float tempC, float humRH);
    String getDisplayContent();
    bool getFrame(uint8_t* buffer, size_t* len);
    bool getDialogFrame(uint8_t* buffer, size_t* len);
    bool getReadingFrame(uint8_t* buffer, size_t* len, int page);
    String getReadingPage(int page);
    int getLastTotalPages() { return _lastTotalPages; }

private:
    String _serverUrl;
    int _lastTotalPages = 0;
    String _extractJsonString(const String& json, const char* key);
};