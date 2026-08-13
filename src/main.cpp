#include <Arduino.h>
#include "wifi_manager.h"
#include "http_client.h"
#include "display.h"
#include "button.h"
#include "audio_recorder.h"
#include "audio_player.h"
#include "secrets.h"

// Global objects
WiFiManager wifi;
HermesClient http;
Display display;
Button button;
AudioRecorder recorder;
AudioPlayer player;

// State machine
enum State {
    STATE_STANDBY,
    STATE_DIALOG_RECORDING,
    STATE_DIALOG_WAITING,
    STATE_READING
};
State currentState = STATE_STANDBY;

// Timing
unsigned long lastStandbyRefresh = 0;
unsigned long dialogSilenceStart = 0;
const unsigned long STANDBY_REFRESH_MS = 300000;  // 5 min
const unsigned long DIALOG_TIMEOUT_MS = 30000;     // 30s

// Reading state
int currentPage = 0;
int totalPages = 0;

// Forward declarations
void handleStandby(ButtonEvent evt);
void handleDialogRecording(ButtonEvent evt);
void handleDialogWaiting(ButtonEvent evt);
void handleReading(ButtonEvent evt);
void refreshStandby();

// Simple JSON string extractor (tolerates spaces after colon)
String jsonStr(const String& json, const char* key) {
    String search = String("\"") + key + "\"";
    int start = json.indexOf(search);
    if (start < 0) return "";
    start += search.length();
    // Skip whitespace and colon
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

void setup() {
    Serial.begin(115200);
    delay(1000);
    Serial.println("\n=== reTerminal E1001 Smart Terminal ===");
    Serial.printf("Chip: %s, Flash: %dMB, PSRAM: %dMB\n",
                  ESP.getChipModel(),
                  ESP.getFlashChipSize() / (1024 * 1024),
                  ESP.getPsramSize() / (1024 * 1024));

    // Init modules
    wifi.begin();
    http.begin(HERMES_SERVER);
    display.begin();
    button.begin();
    // Audio modules init later (need confirmed I2S pins)

    // Show initial standby
    if (wifi.isConnected()) {
        refreshStandby();   // Fetch real content immediately
    } else {
        display.showStandby("--:--", "", "Connecting...", "");
    }
}

void loop() {
    // Serial command: 'D' = dump framebuffer (remote preview)
    if (Serial.available()) {
        char c = Serial.read();
        if (c == 'D') {
            Serial.println("[Cmd] Dumping framebuffer...");
            display.dumpFramebuffer();
        }
    }

    button.update();
    ButtonEvent evt = button.getEvent();

    switch (currentState) {
        case STATE_STANDBY:
            handleStandby(evt);
            break;
        case STATE_DIALOG_RECORDING:
            handleDialogRecording(evt);
            break;
        case STATE_DIALOG_WAITING:
            handleDialogWaiting(evt);
            break;
        case STATE_READING:
            handleReading(evt);
            break;
    }
}

void refreshStandby() {
    if (!wifi.isConnected()) return;
    static uint8_t* frameBuf = nullptr;
    if (frameBuf == nullptr) {
        frameBuf = (uint8_t*)ps_malloc(48000);
        if (!frameBuf) {
            Serial.println("[Standby] PSRAM alloc failed");
            return;
        }
    }
    size_t frameLen = 48000;
    if (http.getFrame(frameBuf, &frameLen) && frameLen == 48000) {
        display.showFrame(frameBuf);
        Serial.println("[Standby] Frame updated");
    } else {
        Serial.println("[Standby] Frame fetch failed, fallback to local render");
        display.showStandby("--:--", "", "服务器不可达", "");
    }
}

void handleStandby(ButtonEvent evt) {
    // Periodic refresh
    if (millis() - lastStandbyRefresh > STANDBY_REFRESH_MS) {
        lastStandbyRefresh = millis();
        refreshStandby();
    }

    // Button events
    if (evt == BTN_SHORT_PRESS) {
        Serial.println("[State] STANDBY -> DIALOG_RECORDING");
        currentState = STATE_DIALOG_RECORDING;
    } else if (evt == BTN_LONG_PRESS) {
        Serial.println("[State] STANDBY -> READING");
        currentPage = 1;
        if (wifi.isConnected()) {
            String content = http.getReadingPage(currentPage);
            if (content.length() > 0) {
                display.showReading(content, currentPage, totalPages);
            }
        }
        currentState = STATE_READING;
    }
}

void handleDialogRecording(ButtonEvent evt) {
    // TODO: When recording is done, upload and get response
    currentState = STATE_DIALOG_WAITING;
    dialogSilenceStart = millis();

    if (wifi.isConnected()) {
        display.showDialog("Hello!", "主人你好，有什么可以帮你的喵~");
    }
}

void handleDialogWaiting(ButtonEvent evt) {
    // Timeout back to standby
    if (millis() - dialogSilenceStart > DIALOG_TIMEOUT_MS) {
        Serial.println("[State] DIALOG -> STANDBY (timeout)");
        display.showStandby("--:--", "", "待机中...", "");
        currentState = STATE_STANDBY;
    }

    // Short press for next dialog turn
    if (evt == BTN_SHORT_PRESS) {
        currentState = STATE_DIALOG_RECORDING;
    }
}

void handleReading(ButtonEvent evt) {
    if (evt == BTN_LONG_PRESS) {
        Serial.println("[State] READING -> STANDBY");
        display.showStandby("--:--", "", "待机中...", "");
        currentState = STATE_STANDBY;
        return;
    }

    // Left/Right button for page flip
    if (evt == BTN_SHORT_PRESS) {
        if (currentPage < totalPages) {
            currentPage++;
        } else {
            currentPage = 1;
        }
        if (wifi.isConnected()) {
            String content = http.getReadingPage(currentPage);
            if (content.length() > 0) {
                display.showReading(content, currentPage, totalPages);
            }
        }
    }
}