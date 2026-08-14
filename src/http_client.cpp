#include "http_client.h"

bool HermesClient::begin(const char* serverUrl) {
    _serverUrl = String(serverUrl);
    // Remove trailing slash
    while (_serverUrl.endsWith("/")) {
        _serverUrl = _serverUrl.substring(0, _serverUrl.length() - 1);
    }
    Serial.printf("[HTTP] Server: %s\n", _serverUrl.c_str());
    return true;
}

// POST WAV as multipart/form-data; returns true on 200 and fills reply/ttsUrl
bool HermesClient::postAudio(const uint8_t* data, size_t len, String& reply, String& ttsUrl) {
    if (!WiFi.isConnected()) {
        Serial.println("[HTTP] WiFi not connected");
        return false;
    }

    // Build multipart/form-data body: --boundary + file field (audio/wav)
    String boundary = "----HermesTerminal";
    boundary += String((uint32_t)esp_random(), HEX);

    String head = "--" + boundary + "\r\n"
                  "Content-Disposition: form-data; name=\"file\"; filename=\"audio.wav\"\r\n"
                  "Content-Type: audio/wav\r\n\r\n";
    String tail = "\r\n--" + boundary + "--\r\n";

    // Allocate PSRAM for body: head + audio + tail
    size_t bodyLen = head.length() + len + tail.length();
    uint8_t* body = (uint8_t*)ps_malloc(bodyLen);
    if (!body) {
        Serial.println("[HTTP] OOM for multipart body");
        return false;
    }
    memcpy(body, head.c_str(), head.length());
    memcpy(body + head.length(), data, len);
    memcpy(body + head.length() + len, tail.c_str(), tail.length());

    WiFiClient wifiClient;
    HTTPClient http;
    String url = _serverUrl + "/api/terminal/audio";

    http.begin(wifiClient, url);
    http.setTimeout(120000);  // STT+LLM+TTS can take a while
    http.addHeader("Content-Type", "multipart/form-data; boundary=" + boundary);

    int code = http.POST(body, bodyLen);
    String resp = (code == HTTP_CODE_OK) ? http.getString() : "";
    http.end();
    free(body);

    Serial.printf("[HTTP] POST audio -> %d (%d bytes)\n", code, resp.length());
    if (code != HTTP_CODE_OK) {
        Serial.printf("[HTTP] body: %.200s\n", resp.c_str());  // show error detail
        return false;
    }

    reply = _extractJsonString(resp, "reply");
    ttsUrl = _extractJsonString(resp, "tts_url");
    // tts_url 是相对路径 (/tts/<session>.wav), 需拼上服务器地址
    if (ttsUrl.length() > 0 && ttsUrl.startsWith("/")) {
        ttsUrl = _serverUrl + ttsUrl;
    }
    Serial.printf("[HTTP] reply: %.60s...\n", reply.c_str());
    return reply.length() > 0;
}

// POST SHT4x telemetry + WiFi RSSI + battery to server for standby rendering
bool HermesClient::postTelemetry(float tempC, float humRH, int rssiDbm, int batteryPct) {
    if (!WiFi.isConnected()) return false;

    WiFiClient wifiClient;
    HTTPClient http;
    // URL 带固件版本, 服务端日志可确认 OTA 后版本切换; 顶栏 UI 版本号也从 fw 参数同步
    String url = _serverUrl + "/api/terminal/telemetry?fw=" + String(FIRMWARE_VERSION);

    String body = "{\"temp\":" + String(tempC, 1) +
                  ",\"hum\":" + String(humRH, 0) +
                  ",\"rssi\":" + String(rssiDbm) +
                  ",\"batt\":" + String(batteryPct) + "}";

    http.begin(wifiClient, url);
    http.setTimeout(5000);
    http.addHeader("Content-Type", "application/json");

    int code = http.POST(body);
    http.end();

    Serial.printf("[HTTP] POST telemetry -> %d\n", code);
    return code == HTTP_CODE_OK;
}

String HermesClient::getDisplayContent() {
    if (!WiFi.isConnected()) return "";

    WiFiClient wifiClient;
    HTTPClient http;
    String url = _serverUrl + "/api/terminal/display";

    http.begin(wifiClient, url);
    http.setTimeout(10000);

    int code = http.GET();
    String body = (code == HTTP_CODE_OK) ? http.getString() : "";
    http.end();

    Serial.printf("[HTTP] GET display -> %d (%d bytes)\n", code, body.length());
    return body;
}

// Download rendered standby frame (48000 bytes, GxEPD2 native format)
bool HermesClient::getFrame(uint8_t* buffer, size_t* len) {
    if (!WiFi.isConnected()) return false;

    WiFiClient wifiClient;
    HTTPClient http;
    String url = _serverUrl + "/api/terminal/frame";

    http.begin(wifiClient, url);
    http.setTimeout(15000);

    int code = http.GET();
    if (code != HTTP_CODE_OK) {
        http.end();
        return false;
    }

    int contentLength = http.getSize();
    if (contentLength <= 0 || (size_t)contentLength > *len) {
        Serial.printf("[HTTP] Frame size %d exceeds buffer %d\n", contentLength, (int)*len);
        http.end();
        return false;
    }

    WiFiClient& stream = http.getStream();
    size_t totalRead = 0;
    while (totalRead < (size_t)contentLength && stream.connected()) {
        int available = stream.available();
        if (available > 0) {
            int bytesRead = stream.read(buffer + totalRead, contentLength - totalRead);
            if (bytesRead > 0) totalRead += bytesRead;
        } else {
            delay(10);
        }
    }

    *len = totalRead;
    http.end();
    Serial.printf("[HTTP] Frame downloaded: %d bytes\n", (int)totalRead);
    return totalRead == (size_t)contentLength && totalRead > 0;
}

// Download rendered dialog frame (48000 bytes, server-side demo content)
bool HermesClient::getDialogFrame(uint8_t* buffer, size_t* len) {
    if (!WiFi.isConnected()) return false;

    WiFiClient wifiClient;
    HTTPClient http;
    String url = _serverUrl + "/api/terminal/dialog-frame";

    http.begin(wifiClient, url);
    http.setTimeout(15000);

    int code = http.GET();
    if (code != HTTP_CODE_OK) {
        Serial.printf("[HTTP] dialog-frame -> %d\n", code);
        http.end();
        return false;
    }

    int contentLength = http.getSize();
    if (contentLength <= 0 || (size_t)contentLength > *len) {
        http.end();
        return false;
    }

    WiFiClient& stream = http.getStream();
    size_t totalRead = 0;
    while (totalRead < (size_t)contentLength && stream.connected()) {
        int available = stream.available();
        if (available > 0) {
            int bytesRead = stream.read(buffer + totalRead, contentLength - totalRead);
            if (bytesRead > 0) totalRead += bytesRead;
        } else {
            delay(10);
        }
    }

    *len = totalRead;
    http.end();
    Serial.printf("[HTTP] Dialog frame: %d bytes\n", (int)totalRead);
    return totalRead == (size_t)contentLength && totalRead > 0;
}

// Download rendered reading frame (48000 bytes); portrait=true 请求竖屏版
bool HermesClient::getReadingFrame(uint8_t* buffer, size_t* len, int page, bool portrait) {
    if (!WiFi.isConnected()) return false;

    WiFiClient wifiClient;
    HTTPClient http;
    String url = _serverUrl + "/api/terminal/reading-frame?page=" + String(page)
               + "&orientation=" + (portrait ? "portrait" : "landscape");

    http.begin(wifiClient, url);
    http.setTimeout(15000);
    const char* headerKeys[] = {"X-Total-Pages"};
    http.collectHeaders(headerKeys, 1);

    int code = http.GET();
    if (code != HTTP_CODE_OK) {
        Serial.printf("[HTTP] reading-frame -> %d\n", code);
        http.end();
        return false;
    }

    int contentLength = http.getSize();
    if (contentLength <= 0 || (size_t)contentLength > *len) {
        http.end();
        return false;
    }

    // Total pages from header
    String totalStr = http.header("X-Total-Pages");
    if (totalStr.length() > 0) {
        _lastTotalPages = totalStr.toInt();
    }

    WiFiClient& stream = http.getStream();
    size_t totalRead = 0;
    while (totalRead < (size_t)contentLength && stream.connected()) {
        int available = stream.available();
        if (available > 0) {
            int bytesRead = stream.read(buffer + totalRead, contentLength - totalRead);
            if (bytesRead > 0) totalRead += bytesRead;
        } else {
            delay(10);
        }
    }

    *len = totalRead;
    http.end();
    Serial.printf("[HTTP] Reading frame p%d: %d bytes (total=%d)\n", page, (int)totalRead, _lastTotalPages);
    return totalRead == (size_t)contentLength && totalRead > 0;
}

// Download rendered wallpaper frame (48000 bytes); totalWallpapers 从响应头取
bool HermesClient::getWallpaperFrame(uint8_t* buffer, size_t* len, int index, int& totalWallpapers) {
    if (!WiFi.isConnected()) return false;

    WiFiClient wifiClient;
    HTTPClient http;
    String url = _serverUrl + "/api/terminal/wallpaper?index=" + String(index);

    http.begin(wifiClient, url);
    http.setTimeout(15000);
    const char* headerKeys[] = {"X-Total-Wallpapers"};
    http.collectHeaders(headerKeys, 1);

    int code = http.GET();
    if (code != HTTP_CODE_OK) {
        Serial.printf("[HTTP] wallpaper #%d -> %d\n", index, code);
        http.end();
        return false;
    }

    int contentLength = http.getSize();
    if (contentLength <= 0 || (size_t)contentLength > *len) {
        http.end();
        return false;
    }

    String totalStr = http.header("X-Total-Wallpapers");
    if (totalStr.length() > 0) {
        totalWallpapers = totalStr.toInt();
    }

    WiFiClient& stream = http.getStream();
    size_t totalRead = 0;
    while (totalRead < (size_t)contentLength && stream.connected()) {
        int available = stream.available();
        if (available > 0) {
            int bytesRead = stream.read(buffer + totalRead, contentLength - totalRead);
            if (bytesRead > 0) totalRead += bytesRead;
        } else {
            delay(10);
        }
    }

    *len = totalRead;
    http.end();
    Serial.printf("[HTTP] wallpaper #%d: %d bytes (total=%d)\n", index, (int)totalRead, totalWallpapers);
    return totalRead == (size_t)contentLength && totalRead > 0;
}

// 时钟局部刷新区域 (区域位图 + X-Clock 头 "x,y,w,h")
bool HermesClient::getClockRegion(uint8_t* buffer, size_t* len, int& rx, int& ry, int& rw, int& rh) {
    if (!WiFi.isConnected()) return false;

    WiFiClient wifiClient;
    HTTPClient http;
    String url = _serverUrl + "/api/terminal/clock";

    http.begin(wifiClient, url);
    http.setTimeout(8000);
    const char* headerKeys[] = {"X-Clock"};
    http.collectHeaders(headerKeys, 1);

    int code = http.GET();
    if (code != HTTP_CODE_OK) {
        http.end();
        return false;
    }

    int contentLength = http.getSize();
    if (contentLength <= 0 || (size_t)contentLength > *len) {
        http.end();
        return false;
    }

    String rc = http.header("X-Clock");
    if (rc.length() > 0) {
        sscanf(rc.c_str(), "%d,%d,%d,%d", &rx, &ry, &rw, &rh);
    }

    WiFiClient& stream = http.getStream();
    size_t totalRead = 0;
    while (totalRead < (size_t)contentLength && stream.connected()) {
        int available = stream.available();
        if (available > 0) {
            int bytesRead = stream.read(buffer + totalRead, contentLength - totalRead);
            if (bytesRead > 0) totalRead += bytesRead;
        } else {
            delay(10);
        }
    }

    *len = totalRead;
    http.end();
    return totalRead == (size_t)contentLength && totalRead > 0 && rw > 0 && rh > 0;
}

String HermesClient::getReadingPage(int page) {
    if (!WiFi.isConnected()) return "";

    WiFiClient wifiClient;
    HTTPClient http;
    String url = _serverUrl + "/api/terminal/reading?page=" + String(page);

    http.begin(wifiClient, url);
    http.setTimeout(10000);

    int code = http.GET();
    String body = (code == HTTP_CODE_OK) ? http.getString() : "";
    http.end();

    Serial.printf("[HTTP] GET reading page %d -> %d (%d bytes)\n", page, code, body.length());
    return body;
}

bool HermesClient::getTTSData(const char* url, uint8_t* buffer, size_t* len) {
    if (!WiFi.isConnected()) return false;

    // Download TTS audio from absolute URL
    WiFiClient wifiClient;
    HTTPClient http;
    http.begin(wifiClient, url);
    http.setTimeout(30000);

    int code = http.GET();
    if (code != HTTP_CODE_OK) {
        Serial.printf("[HTTP] TTS GET -> %d\n", code);
        http.end();
        return false;
    }

    int contentLength = http.getSize();
    if (contentLength <= 0 || (size_t)contentLength > *len) {
        Serial.printf("[HTTP] TTS size %d exceeds buffer %d\n", contentLength, (int)*len);
        http.end();
        return false;
    }

    WiFiClient& stream = http.getStream();
    size_t totalRead = 0;
    while (totalRead < (size_t)contentLength && stream.connected()) {
        int available = stream.available();
        if (available > 0) {
            int bytesRead = stream.read(buffer + totalRead, contentLength - totalRead);
            if (bytesRead > 0) totalRead += bytesRead;
        } else {
            delay(10);
        }
    }

    *len = totalRead;
    http.end();

    Serial.printf("[HTTP] TTS downloaded: %d bytes\n", (int)totalRead);
    return totalRead == (size_t)contentLength && totalRead > 0;
}

// Simple JSON string extractor (tolerates spaces after colon)
String HermesClient::_extractJsonString(const String& json, const char* key) {
    String search = String("\"") + key + "\"";
    int start = json.indexOf(search);
    if (start < 0) return "";
    start += search.length();
    while (start < (int)json.length() && (json[start] == ' ' || json[start] == '\t')) start++;
    if (start >= (int)json.length() || json[start] != ':') return "";
    start++;
    while (start < (int)json.length() && (json[start] == ' ' || json[start] == '\t')) start++;
    if (start >= (int)json.length() || json[start] != '"') return "";
    start++;
    int end = json.indexOf("\"", start);
    if (end < 0) return "";
    return json.substring(start, end);
}

// ── OTA ──────────────────────────────────────────────────────────────
#include <Update.h>

// 查询服务端最新固件版本; 若比本地新, 填 latestVersion 并返回 true
bool HermesClient::checkFirmwareUpdate(String& latestVersion) {
    if (!WiFi.isConnected()) return false;

    WiFiClient wifiClient;
    HTTPClient http;
    String url = _serverUrl + "/api/terminal/firmware/version";
    http.begin(wifiClient, url);
    http.setTimeout(10000);

    int code = http.GET();
    String resp = (code == HTTP_CODE_OK) ? http.getString() : "";
    http.end();

    if (code != HTTP_CODE_OK || resp.isEmpty()) {
        Serial.printf("[OTA] version check failed: %d\n", code);
        return false;
    }

    latestVersion = _extractJsonString(resp, "version");
    if (latestVersion.isEmpty()) return false;

    int cmp = strcmp(latestVersion.c_str(), FIRMWARE_VERSION);
    bool newer = (cmp > 0);  // 服务端版本号大于本地
    Serial.printf("[OTA] local=%s remote=%s -> %s\n",
                  FIRMWARE_VERSION, latestVersion.c_str(), newer ? "update" : "up-to-date");
    return newer;
}

// 下载固件并写入备用 OTA 分区; 成功返回 true (调用方随后重启生效)
bool HermesClient::downloadAndFlashFirmware() {
    if (!WiFi.isConnected()) {
        Serial.println("[OTA] WiFi not connected");
        return false;
    }

    WiFiClient wifiClient;
    HTTPClient http;
    String url = _serverUrl + "/api/terminal/firmware/bin";
    http.begin(wifiClient, url);
    http.setTimeout(60000);  // 固件 ~1MB, 留足时间

    int code = http.GET();
    if (code != HTTP_CODE_OK) {
        Serial.printf("[OTA] download failed: %d\n", code);
        http.end();
        return false;
    }

    int contentLength = http.getSize();
    if (contentLength <= 0 || contentLength > 0x400000) {
        Serial.printf("[OTA] bad size: %d\n", contentLength);
        http.end();
        return false;
    }

    Serial.printf("[OTA] downloading %d bytes...\n", contentLength);

    // Update 库默认写入当前运行 OTA 分区的另一个 (app1), 完成后自动标记切换
    if (!Update.begin(contentLength)) {
        Serial.printf("[OTA] Update.begin failed: %s\n", Update.errorString());
        http.end();
        return false;
    }

    WiFiClient* stream = http.getStreamPtr();
    size_t written = Update.writeStream(*stream);
    if (written != (size_t)contentLength) {
        Serial.printf("[OTA] short write: %u/%d\n", (unsigned)written, contentLength);
        Update.abort();
        http.end();
        return false;
    }

    if (!Update.end()) {
        Serial.printf("[OTA] Update.end failed: %s\n", Update.errorString());
        http.end();
        return false;
    }

    http.end();
    Serial.println("[OTA] flash OK, rebooting...");
    return true;
}