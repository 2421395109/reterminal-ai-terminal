#pragma once
#include <WiFi.h>
#include <WiFiClient.h>
#include <HTTPClient.h>
#include <Arduino.h>

// 当前固件版本 (OTA 对比用; 与服务端 firmware/version.json 对照; 待机页顶栏同源显示)
#define FIRMWARE_VERSION "1.0.5"

class HermesClient {
public:
    bool begin(const char* serverUrl);
    bool postAudio(const uint8_t* data, size_t len, String& reply, String& ttsUrl);
    bool getTTSData(const char* url, uint8_t* buffer, size_t* len);
    bool postTelemetry(float tempC, float humRH, int rssiDbm, int batteryPct);
    String getDisplayContent();
    bool getFrame(uint8_t* buffer, size_t* len);
    bool getDialogFrame(uint8_t* buffer, size_t* len);
    bool getReadingFrame(uint8_t* buffer, size_t* len, int page, bool portrait);
    bool getWallpaperFrame(uint8_t* buffer, size_t* len, int index, int& totalWallpapers);
    bool getClockRegion(uint8_t* buffer, size_t* len, int& rx, int& ry, int& rw, int& rh);
    String getReadingPage(int page);
    int getLastTotalPages() { return _lastTotalPages; }

    // OTA: 查询最新版本号, 有新版则返回 true 并填 latestVersion
    bool checkFirmwareUpdate(String& latestVersion);
    // OTA: 下载固件并烧录到备用 OTA 分区; 成功返回 true (调用方应重启)
    bool downloadAndFlashFirmware();

private:
    String _serverUrl;
    int _lastTotalPages = 0;
    String _extractJsonString(const String& json, const char* key);
};