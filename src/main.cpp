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
int currentPage = 1;
int totalPages = 1;

// Forward declarations
void handleStandby(ButtonState btn);
void handleDialogRecording(ButtonState btn);
void handleDialogWaiting(ButtonState btn);
void handleReading(ButtonState btn);
void refreshStandby();
void enterReading();
void gotoReadingPage(int page);
void routeButton(ButtonState btn);

// Frame buffer (PSRAM)
static uint8_t* frameBuf = nullptr;
static uint8_t* ensureFrameBuf() {
    if (frameBuf == nullptr) {
        frameBuf = (uint8_t*)ps_malloc(48000);
    }
    return frameBuf;
}

void setup() {
    Serial.begin(115200);
    delay(1000);
    Serial.println("\n=== reTerminal E1001 Smart Terminal ===");
    Serial.printf("Chip: %s, Flash: %dMB, PSRAM: %dMB\n",
                  ESP.getChipModel(),
                  ESP.getFlashChipSize() / (1024 * 1024),
                  ESP.getPsramSize() / (1024 * 1024));

    wifi.begin();
    http.begin(HERMES_SERVER);
    display.begin();
    button.begin();
    // Audio: onboard PDM mic (PWR=38, CLK=42, DATA=41) + I2S DAC speaker (8-pin exp, TODO)
    recorder.begin();
    // player.begin();  // speaker pins still placeholder (15/16/17), enable after wiring

    if (wifi.isConnected()) {
        refreshStandby();
    } else {
        display.showStandby("--:--", "", "Connecting...", "");
    }
}

void loop() {
    // Serial commands for remote testing:
    //   D=dump screen, S=SELECT short, T=SELECT long, R=RIGHT short, B=LEFT short
    if (Serial.available()) {
        char c = Serial.read();
        ButtonState fake = {KEY_NONE, BTN_NONE};
        switch (c) {
            case 'D': display.dumpFramebuffer(); break;
            case 'S': fake = {KEY_SELECT, BTN_SHORT_PRESS}; break;
            case 'T': fake = {KEY_SELECT, BTN_LONG_PRESS}; break;
            case 'R': fake = {KEY_RIGHT, BTN_SHORT_PRESS}; break;
            case 'B': fake = {KEY_LEFT, BTN_SHORT_PRESS}; break;
        }
        if (fake.event != BTN_NONE) {
            Serial.printf("[Cmd] key=%d event=%d\n", fake.key, fake.event);
            routeButton(fake);
        }
    }

    button.update();
    ButtonState btn = button.getState();
    if (btn.event != BTN_NONE) {
        routeButton(btn);
    }
}

void routeButton(ButtonState btn) {
    switch (currentState) {
        case STATE_STANDBY: handleStandby(btn); break;
        case STATE_DIALOG_RECORDING: handleDialogRecording(btn); break;
        case STATE_DIALOG_WAITING: handleDialogWaiting(btn); break;
        case STATE_READING: handleReading(btn); break;
    }
}

void refreshStandby() {
    if (!wifi.isConnected()) return;
    uint8_t* buf = ensureFrameBuf();
    if (!buf) return;
    size_t frameLen = 48000;
    if (http.getFrame(buf, &frameLen) && frameLen == 48000) {
        display.showFrame(buf);
        Serial.println("[Standby] Frame updated");
    } else {
        display.showStandby("--:--", "", "服务器不可达", "");
    }
}

void handleStandby(ButtonState btn) {
    if (millis() - lastStandbyRefresh > STANDBY_REFRESH_MS) {
        lastStandbyRefresh = millis();
        refreshStandby();
    }

    if (btn.event == BTN_SHORT_PRESS && btn.key == KEY_SELECT) {
        Serial.println("[State] STANDBY -> DIALOG (SELECT short)");
        currentState = STATE_DIALOG_RECORDING;
    } else if (btn.event == BTN_LONG_PRESS && btn.key == KEY_SELECT) {
        Serial.println("[State] STANDBY -> READING (SELECT long)");
        enterReading();
    }
}

void enterReading() {
    currentPage = 1;
    totalPages = 1;
    currentState = STATE_READING;
    gotoReadingPage(1);
}

void gotoReadingPage(int page) {
    if (!wifi.isConnected()) return;
    uint8_t* buf = ensureFrameBuf();
    if (!buf) return;
    size_t frameLen = 48000;
    if (http.getReadingFrame(buf, &frameLen, page) && frameLen == 48000) {
        display.showFrame(buf);
        currentPage = page;
        totalPages = http.getLastTotalPages();
        if (totalPages < 1) totalPages = 1;
        Serial.printf("[Reading] page %d/%d\n", currentPage, totalPages);
    }
}

void handleDialogRecording(ButtonState btn) {
    // TODO: When recording is done, upload and get response
    currentState = STATE_DIALOG_WAITING;
    dialogSilenceStart = millis();

    if (wifi.isConnected()) {
        uint8_t* buf = ensureFrameBuf();
        if (buf) {
            size_t frameLen = 48000;
            if (http.getDialogFrame(buf, &frameLen) && frameLen == 48000) {
                display.showFrame(buf);
                return;
            }
        }
        display.showDialog("Hello!", "主人你好，有什么可以帮你的喵~");
    }
}

void handleDialogWaiting(ButtonState btn) {
    if (millis() - dialogSilenceStart > DIALOG_TIMEOUT_MS) {
        Serial.println("[State] DIALOG -> STANDBY (timeout)");
        refreshStandby();
        currentState = STATE_STANDBY;
        return;
    }

    if (btn.event == BTN_SHORT_PRESS && btn.key == KEY_SELECT) {
        Serial.println("[State] DIALOG -> RECORDING (next turn)");
        currentState = STATE_DIALOG_RECORDING;
    } else if (btn.event == BTN_LONG_PRESS && btn.key == KEY_SELECT) {
        Serial.println("[State] DIALOG -> STANDBY (exit)");
        refreshStandby();
        currentState = STATE_STANDBY;
    }
}

void handleReading(ButtonState btn) {
    if (btn.event == BTN_LONG_PRESS && btn.key == KEY_SELECT) {
        Serial.println("[State] READING -> STANDBY");
        refreshStandby();
        currentState = STATE_STANDBY;
    } else if (btn.event == BTN_SHORT_PRESS && btn.key == KEY_RIGHT) {
        if (currentPage < totalPages) gotoReadingPage(currentPage + 1);
    } else if (btn.event == BTN_SHORT_PRESS && btn.key == KEY_LEFT) {
        if (currentPage > 1) gotoReadingPage(currentPage - 1);
    }
}