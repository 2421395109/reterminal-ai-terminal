#pragma once
#include <WiFiClient.h>
#include <HTTPClient.h>
#include <Arduino.h>

class HermesClient {
public:
    bool begin(const char* serverUrl);
    bool postAudio(const uint8_t* data, size_t len);
    String getDisplayContent();
    bool getFrame(uint8_t* buffer, size_t* len);
    bool getDialogFrame(uint8_t* buffer, size_t* len);
    String getReadingPage(int page);
    bool getTTSData(uint8_t* buffer, size_t* len);

private:
    String _serverUrl;
    String _extractJsonString(const String& json, const char* key);
};