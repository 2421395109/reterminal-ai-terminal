#include <Arduino.h>
#include "wifi_manager.h"
#include "http_client.h"
#include "display.h"
#include "button.h"
#include "audio_recorder.h"
#include "audio_player.h"
#include "sensor.h"
#include "secrets.h"

// Global objects
WiFiManager wifi;
HermesClient http;
Display display;
Button button;
AudioRecorder recorder;
AudioPlayer player;
SHT4xSensor sensor;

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
void runMicTest();

// Frame buffer (PSRAM)
static uint8_t* frameBuf = nullptr;
static uint8_t* ensureFrameBuf() {
    if (frameBuf == nullptr) {
        frameBuf = (uint8_t*)ps_malloc(48000);
    }
    return frameBuf;
}

// Buzzer (GPIO45, onboard passive buzzer) — alert patterns per Seeed wiki
// Uses direct LEDC API (core 3.x tone() has a queue/LEDC-init bug on this board)
#define BUZZER_PIN   45
#define BUZZER_CHAN  0
void beep(int freq, int durationMs) {
    ledcSetup(BUZZER_CHAN, freq, 8);
    ledcAttachPin(BUZZER_PIN, BUZZER_CHAN);
    ledcWrite(BUZZER_CHAN, 128);   // 50% duty
    delay(durationMs);
    ledcWrite(BUZZER_CHAN, 0);
    ledcDetachPin(BUZZER_PIN);
}
void beepSingle() { beep(1500, 120); }              // confirm: start listening
void beepDouble() { beep(2000, 80); delay(90); beep(2000, 80); }  // done speaking
void beepTriple() { beep(1500, 80); delay(90); beep(1800, 80); delay(90); beep(2200, 120); }  // response ready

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
    // SHT4x temp/humidity sensor (I2C SDA=19 SCL=20)
    sensor.begin();

    if (wifi.isConnected()) {
        refreshStandby();
    } else {
        display.showStandby("--:--", "", "Connecting...", "");
    }
}

void loop() {
    // Serial commands for remote testing:
    //   D=dump screen, S=SELECT short, T=SELECT long, R=RIGHT short, B=LEFT short
    //   M=mic test: record 3s, report sample stats (nonzero ratio, peak, rms)
    if (Serial.available()) {
        char c = Serial.read();
        ButtonState fake = {KEY_NONE, BTN_NONE};
        switch (c) {
            case 'D': display.dumpFramebuffer(); break;
            case 'S': fake = {KEY_SELECT, BTN_SHORT_PRESS}; break;
            case 'T': fake = {KEY_SELECT, BTN_LONG_PRESS}; break;
            case 'R': fake = {KEY_RIGHT, BTN_SHORT_PRESS}; break;
            case 'B': fake = {KEY_LEFT, BTN_SHORT_PRESS}; break;
            case 'M': runMicTest(); break;
        }
        if (fake.event != BTN_NONE) {
            Serial.printf("[Cmd] key=%d event=%d\n", fake.key, fake.event);
            routeButton(fake);
        }
    }

    button.update();
    ButtonState btn = button.getState();
    // Always run current state handler every frame: it checks recording done,
    // timeouts, and standby refresh — buttons are just optional input.
    routeButton(btn);
}

// Mic self-test: record with VAD, then report stats so we can verify audio is real
void runMicTest() {
    Serial.println("[MicTest] starting recording (VAD, max 10s)...");
    if (recorder.isDone()) recorder.reset();
    if (recorder.isRecording()) { Serial.println("[MicTest] already recording, abort"); return; }

    beepSingle();
    recorder.startRecording();

    // Wait for record to finish (VAD early stop or 10s cap, plus margin)
    unsigned long t0 = millis();
    while (!recorder.isDone() && millis() - t0 < 11000) {
        delay(50);
    }

    const uint8_t* buf = recorder.getBuffer();
    size_t size = recorder.getSize();
    if (!buf || size <= 44) {
        Serial.printf("[MicTest] FAIL: no data (size=%u)\n", size);
        return;
    }

    // Analyze PCM samples (16-bit LE, mono, skip 44-byte WAV header)
    size_t samples = (size - 44) / 2;
    double sumSq = 0;
    int32_t peak = 0;
    uint32_t nonzero = 0;
    const int16_t* pcm = (const int16_t*)(buf + 44);
    for (size_t i = 0; i < samples; i++) {
        int32_t v = pcm[i];
        int32_t a = v < 0 ? -v : v;
        if (a > peak) peak = a;
        if (a > 32) nonzero++;   // ignore near-silent noise floor
        sumSq += (double)v * v;
    }
    double rms = sqrt(sumSq / samples);
    Serial.printf("[MicTest] bytes=%u samples=%u peak=%d rms=%.1f nonzero=%u (%.1f%%)\n",
                  size, samples, peak, rms, nonzero,
                  samples ? 100.0 * nonzero / samples : 0.0);
    Serial.println(peak > 200 ? "[MicTest] PASS: mic captured real audio"
                              : "[MicTest] WARN: mostly silence — check PDM wiring/power");
    recorder.reset();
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

    // 读 SHT4x 温湿度并上报服务器 (待机帧渲染用)
    if (sensor.isPresent()) {
        float t = 0, h = 0;
        if (sensor.read(t, h)) {
            http.postTelemetry(t, h);
        }
    }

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
        beepSingle();  // "start listening" confirm
        if (recorder.isDone()) recorder.reset();
        if (!recorder.isRecording()) recorder.startRecording();
        display.showDialog("小墨在听…", "请说话，说完停顿即可，最长 10 秒喵~");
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
    // Wait for recording to finish (5s window), then upload to server
    if (recorder.isDone()) {
        beepDouble();  // "done speaking"
        size_t size = recorder.getSize();
        Serial.printf("[Rec] captured %u bytes, uploading...\n", size);

        // Upload WAV -> STT -> LLM -> TTS (server-side chain)
        String reply = "";
        String ttsUrl = "";
        bool ok = wifi.isConnected() && http.postAudio(recorder.getBuffer(), size, reply, ttsUrl);

        // Download TTS audio (future: play via I2S DAC speaker)
        if (ok && ttsUrl.length() > 0) {
            uint8_t* audioBuf = (uint8_t*)ps_malloc(500000);  // up to ~500KB
            if (audioBuf) {
                size_t audioLen = 500000;
                if (http.getTTSData(ttsUrl.c_str(), audioBuf, &audioLen)) {
                    Serial.printf("[Audio] TTS downloaded: %d bytes (playback TBD)\n", audioLen);
                }
                free(audioBuf);
            }
        }

        currentState = STATE_DIALOG_WAITING;
        dialogSilenceStart = millis();

        // Show the dialog frame (server renders latest user/reply conversation)
        uint8_t* buf = ensureFrameBuf();
        if (buf && ok) {
            size_t frameLen = 48000;
            if (http.getDialogFrame(buf, &frameLen) && frameLen == 48000) {
                display.showFrame(buf);
                beepTriple();  // response ready
                return;
            }
        }
        // Fallback: local text
        display.showDialog("你说：", ok ? reply : "网络不通喵~ 稍后再试试");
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