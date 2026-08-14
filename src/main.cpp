#include <Arduino.h>
#include "wifi_manager.h"
#include "http_client.h"
#include "display.h"
#include "button.h"
#include "audio_recorder.h"
#include "audio_player.h"
#include "sensor.h"
#include "wakeword.h"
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

// ⚠️ 唤醒词功能暂时禁用 (2026-08-14): ESP-SR 库反复 sr_stop/sr_start 后 AFE 假活
// (第二次监听"初始化成功"但检测不到词), 根治方案(唤醒常驻+pause)待做, 先只用按钮唤醒。
#define WAKEWORD_DISABLED 1

// Timing
unsigned long lastStandbyRefresh = 0;
unsigned long lastClockRefresh = 0;      // 时钟局部刷新 (每分钟)
unsigned long dialogSilenceStart = 0;
const unsigned long STANDBY_REFRESH_MS = 300000;  // 5 min 整屏刷新
const unsigned long CLOCK_REFRESH_MS = 60000;     // 1 min 时钟局部刷新
const unsigned long DIALOG_TIMEOUT_MS = 30000;     // 30s

// Reading state
int currentPage = 1;
int totalPages = 1;
bool readingPortrait = false;   // 阅读模式方向: false=横屏, true=竖屏 (RIGHT 长按切换)

// Wallpaper state (待机态): -1=UI 模式, 0..N-1=壁纸模式第 N 张 (RIGHT/LEFT 短按循环切换)
int wallpaperIndex = -1;
int totalWallpapers = 0;

// Forward declarations
void handleStandby(ButtonState btn);
void handleDialogRecording(ButtonState btn);
void handleDialogWaiting(ButtonState btn);
void handleReading(ButtonState btn);
void refreshStandby();
void refreshClockRegion();
void enterReading();
bool loadWallpaper(int index);
void gotoReadingPage(int page);
void routeButton(ButtonState btn);
void enterStandby();
void startDialogRecording(bool playTone = true);
void runMicTest();
void dumpRecording();
void runOtaUpdate();

// Frame buffer (PSRAM)
static uint8_t* frameBuf = nullptr;
static uint8_t* ensureFrameBuf() {
    if (frameBuf == nullptr) {
        frameBuf = (uint8_t*)ps_malloc(48000);
    }
    return frameBuf;
}

// Buzzer (GPIO45, onboard passive buzzer) — alert patterns per Seeed wiki
// Uses direct LEDC API. NOTE: core 3.3 (pioarduino) renamed legacy API:
//   ledcSetup+ledcAttachPin -> ledcAttach(pin,freq,res); ledcDetachPin -> ledcDetach(pin)
//   ledcWrite now takes pin (not channel). Guarded for both core versions.
#define BUZZER_PIN   45
#define BUZZER_CHAN  0
void beep(int freq, int durationMs) {
#if defined(ESP_ARDUINO_VERSION) && ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 3, 0)
    ledcAttach(BUZZER_PIN, freq, 8);
    ledcWrite(BUZZER_PIN, 128);   // 50% duty
    delay(durationMs);
    ledcWrite(BUZZER_PIN, 0);
    ledcDetach(BUZZER_PIN);
#else
    ledcSetup(BUZZER_CHAN, freq, 8);
    ledcAttachPin(BUZZER_PIN, BUZZER_CHAN);
    ledcWrite(BUZZER_CHAN, 128);   // 50% duty
    delay(durationMs);
    ledcWrite(BUZZER_CHAN, 0);
    ledcDetachPin(BUZZER_PIN);
#endif
}
void beepSingle() { beep(1500, 120); }              // confirm: start listening
void beepDouble() { beep(2000, 80); delay(90); beep(2000, 80); }  // done speaking
void beepTriple() { beep(1500, 80); delay(90); beep(1800, 80); delay(90); beep(2200, 120); }  // response ready

// ── 电池采样 (官方 Battery_Monitor 公式) ─────────────────────────────
// GPIO1 = VBAT ADC, GPIO21 = 采样使能; analogReadMilliVolts(1) 为分压后电压, ×2 = 实际电池电压
#define BATTERY_ADC_PIN    1
#define BATTERY_ENABLE_PIN 21
int readBatteryPercent() {
    pinMode(BATTERY_ENABLE_PIN, OUTPUT);
    digitalWrite(BATTERY_ENABLE_PIN, HIGH);
    delay(5);
    analogReadResolution(12);
    analogSetPinAttenuation(BATTERY_ADC_PIN, ADC_11db);
    int mv = analogReadMilliVolts(BATTERY_ADC_PIN);
    digitalWrite(BATTERY_ENABLE_PIN, LOW);
    float v = mv / 1000.0f * 2.0f;   // 2x 分压 → 实际电压
    // 锂电 3.0-4.2V 线性映射到 0-100%
    int pct = (int)((v - 3.0f) / (4.2f - 3.0f) * 100.0f);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    Serial.printf("[Batt] mv=%d V=%.2f pct=%d\n", mv, v, pct);
    return pct;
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
    // Audio: 待机阶段由 ESP-SR 占用 PDM 麦做唤醒；录音器进入对话态时再初始化。
    // recorder.begin();  // deferred until wakeword/button triggers dialog
    // player.begin();  // speaker pins still placeholder (15/16/17), enable after wiring
    // SHT4x temp/humidity sensor (I2C SDA=19 SCL=20)
    sensor.begin();

    // 默认进入待机并启动唤醒词监听。
    enterStandby();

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
            case 'W': dumpRecording(); break;   // 录音并串口 dump PCM (频谱分析)
            case 'U': runOtaUpdate(); break;    // 手动检查并执行 OTA 升级
            case 'X': display.testPattern(1); break;   // 全黑
            case 'Y': display.testPattern(2); break;   // 上半黑下半白
            case 'Z': display.testPattern(0); break;   // 全白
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

    // 唤醒词检测标志由 ESP_SR 回调设置，在主循环里做状态切换，避免在回调里
    // 直接卸载 I2S/ESP_SR 造成竞态。
#ifndef WAKEWORD_DISABLED
    if (wakewordDetected) {
        wakewordDetected = false;
        if (currentState == STATE_STANDBY) {
            Serial.println("[WakeWord] detected -> DIALOG");
            startDialogRecording(false);  // 回调已响蜂鸣
        }
    }
#endif

    // OTA 自动检查: 开机 60s 后首次, 之后每 6 小时; 仅在待机态执行 (不打断对话/阅读)
    static unsigned long nextOtaCheck = 60000;  // 首次在启动 60s 后
    unsigned long now = millis();
    if (currentState == STATE_STANDBY && wifi.isConnected() && now >= nextOtaCheck) {
        nextOtaCheck = now + 6UL * 3600UL * 1000UL;  // 之后每 6h 检查一次
        runOtaUpdate();
    }
}

// Mic self-test: record with VAD, then report stats so we can verify audio is real
void runMicTest() {
    Serial.println("[MicTest] starting recording (VAD, max 10s)...");
    if (wakewordIsRunning()) wakewordEnd();
    if (!recorder.isInitialized() && !recorder.begin()) {
        Serial.println("[MicTest] recorder init failed");
        return;
    }
    if (recorder.isDone()) recorder.reset();
    if (recorder.isRecording()) { Serial.println("[MicTest] already recording, abort"); return; }

    beepSingle();
    delay(300);  // 蜂鸣余音衰减, 避免污染 VAD 基线(蜂鸣与麦邻近)
    recorder.startRecording();

    // Wait for record to finish (VAD early stop or 20s cap, plus margin)
    unsigned long t0 = millis();
    while (!recorder.isDone() && millis() - t0 < 21000) {
        delay(50);
    }

    const uint8_t* buf = recorder.getBuffer();
    size_t size = recorder.getSize();
    if (!buf || size <= 44) {
        Serial.printf("[MicTest] FAIL: no data (size=%u)\n", size);
        enterStandby();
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
    enterStandby();
}

void routeButton(ButtonState btn) {
    switch (currentState) {
        case STATE_STANDBY: handleStandby(btn); break;
        case STATE_DIALOG_RECORDING: handleDialogRecording(btn); break;
        case STATE_DIALOG_WAITING: handleDialogWaiting(btn); break;
        case STATE_READING: handleReading(btn); break;
    }
}

// 录音并串口 dump 前 2000 个 PCM 样本 (16-bit LE, 十六进制) — 用于频谱/波形分析
void dumpRecording() {
    Serial.println("[DumpRec] starting 2s recording...");
    if (wakewordIsRunning()) wakewordEnd();
    if (!recorder.isInitialized() && !recorder.begin()) {
        Serial.println("[DumpRec] recorder init failed");
        return;
    }
    if (recorder.isDone()) recorder.reset();
    beepSingle();
    delay(300);  // 蜂鸣余音衰减, 避免污染 VAD 基线(蜂鸣与麦邻近)
    recorder.startRecording();
    unsigned long t0 = millis();
    while (!recorder.isDone() && millis() - t0 < 3000) delay(20);
    const uint8_t* buf = recorder.getBuffer();
    size_t size = recorder.getSize();
    Serial.printf("[DumpRec] captured %u bytes\n", size);
    if (buf && size > 44) {
        size_t n = min((size - 44) / 2, (size_t)2000);
        const int16_t* pcm = (const int16_t*)(buf + 44);
        Serial.print("[DumpRec] PCM:");
        for (size_t i = 0; i < n; i++) {
            if (i % 16 == 0) Serial.println();
            Serial.printf("%04x ", (uint16_t)pcm[i]);
        }
        Serial.println();
        Serial.println("[DumpRec] END");
    }
    recorder.reset();
    enterStandby();
}

// OTA 升级: 检查服务端版本, 有新版则下载烧录并重启 (串口 'U' 手动触发, 或定时自动检查)
void runOtaUpdate() {
    Serial.println("[OTA] checking for update...");
    if (!wifi.isConnected()) {
        Serial.println("[OTA] WiFi not connected, skip");
        return;
    }

    String latest;
    if (!http.checkFirmwareUpdate(latest)) {
        Serial.println("[OTA] no update available");
        return;
    }

    // 进入更新流程: 蜂鸣提示 + 显示更新中
    beepSingle();
    display.showStandby("OTA", "", "Updating to v" + latest + "...", "");

    // OTA 期间不能有录音/唤醒任务占用 I2S (唤醒已禁用; 若在对话态则先回待机)
    if (currentState != STATE_STANDBY) {
        enterStandby();
    }

    if (http.downloadAndFlashFirmware()) {
        Serial.println("[OTA] success, rebooting in 500ms...");
        delay(500);
        ESP.restart();
    } else {
        Serial.println("[OTA] FAILED, keeping current firmware");
        beep(200, 300);
        delay(300);
        beep(200, 300);
        enterStandby();
    }
}

void enterStandby() {
    // 释放对话态可能仍在占用的 legacy I2S 驱动，再把 PDM 麦交还给 ESP-SR。
    if (recorder.isInitialized()) {
        recorder.end();
    }
#ifndef WAKEWORD_DISABLED
    if (!wakewordIsRunning()) {
        wakewordBegin();
    }
#endif
    wallpaperIndex = -1;   // 回到 UI 模式 (壁纸模式不跨状态保留)
    currentState = STATE_STANDBY;
}

void startDialogRecording(bool playTone) {
    // 停止 ESP-SR，释放其使用的 I2SClass，然后初始化 legacy recorder。
    if (wakewordIsRunning()) {
        wakewordEnd();
    }

    if (!recorder.isInitialized() && !recorder.begin()) {
        Serial.println("[Dialog] recorder init failed");
        return;
    }

    if (recorder.isDone()) recorder.reset();
    if (playTone) {
        beepSingle();
        delay(300);  // ⚠️ 等蜂鸣余音衰减再启动录音 — 蜂鸣与麦邻近(rms 2万+), 否则污染 VAD 300ms 基线 → 说话被当静音提前结束
    } else {
        // 唤醒路径: 蜂鸣已在 ESP_SR 回调里响过, 同样等余音衰减
        delay(300);
    }
    if (!recorder.isRecording() && !recorder.startRecording()) {
        Serial.println("[Dialog] recorder start failed");
        return;
    }

    display.showDialog("小墨在听…", "请说话，说完停顿即可，最长 20 秒喵~");
    currentState = STATE_DIALOG_RECORDING;
}

void refreshStandby() {
    if (!wifi.isConnected()) return;

    // 读 SHT4x 温湿度 + WiFi RSSI + 电池电量, 上报服务器 (待机帧顶栏渲染用)
    if (sensor.isPresent()) {
        float t = 0, h = 0;
        if (sensor.read(t, h)) {
            int rssi = WiFi.RSSI();
            int batt = readBatteryPercent();
            http.postTelemetry(t, h, rssi, batt);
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

// 时钟区域每分钟局部刷新 (服务端渲染小区域位图, 0.4s 局部刷新, 分钟走准)
void refreshClockRegion() {
    uint8_t* buf = ensureFrameBuf();
    if (!buf) return;
    size_t len = 48000;
    int rx = 0, ry = 0, rw = 0, rh = 0;
    if (http.getClockRegion(buf, &len, rx, ry, rw, rh)) {
        display.showClockRegion(buf, rx, ry, rw, rh);
    }
}

void handleStandby(ButtonState btn) {
    // UI 模式才做定时刷新; 壁纸模式保持壁纸显示
    if (wallpaperIndex < 0 && wifi.isConnected()) {
        unsigned long now = millis();
        // 时钟每分钟局部刷新 (0.4s 局部刷新, 分钟走准)
        if (now - lastClockRefresh >= CLOCK_REFRESH_MS) {
            lastClockRefresh = now;
            refreshClockRegion();
        }
        // 其他内容每 5 分钟整屏刷新 (时间/温湿度/天气/待办)
        if (now - lastStandbyRefresh >= STANDBY_REFRESH_MS) {
            lastStandbyRefresh = now;
            refreshStandby();
        }
    }

    if (btn.event == BTN_SHORT_PRESS && btn.key == KEY_SELECT) {
        Serial.println("[State] STANDBY -> DIALOG (SELECT short)");
        startDialogRecording(true);
    } else if (btn.event == BTN_LONG_PRESS && btn.key == KEY_SELECT) {
        Serial.println("[State] STANDBY -> READING (SELECT long)");
        enterReading();
    } else if (btn.event == BTN_SHORT_PRESS && btn.key == KEY_RIGHT) {
        // 下一状态: UI(-1) → 壁纸0 → … → 壁纸N-1 → UI (循环)
        int n = totalWallpapers > 0 ? totalWallpapers : 1;
        int st = wallpaperIndex + 1;              // -1 → 0 (UI 占一个槽位)
        st = (st + 1) % (n + 1);
        wallpaperIndex = st - 1;
        Serial.printf("[Wallpaper] next -> %d (total %d)\n", wallpaperIndex, totalWallpapers);
        if (wallpaperIndex < 0) {
            refreshStandby();
        } else if (!loadWallpaper(wallpaperIndex)) {
            wallpaperIndex = -1;                  // 请求失败回退 UI
            refreshStandby();
        }
    } else if (btn.event == BTN_SHORT_PRESS && btn.key == KEY_LEFT) {
        int n = totalWallpapers > 0 ? totalWallpapers : 1;
        int st = wallpaperIndex + 1;
        st = (st - 1 + n + 1) % (n + 1);
        wallpaperIndex = st - 1;
        Serial.printf("[Wallpaper] prev -> %d (total %d)\n", wallpaperIndex, totalWallpapers);
        if (wallpaperIndex < 0) {
            refreshStandby();
        } else if (!loadWallpaper(wallpaperIndex)) {
            wallpaperIndex = -1;
            refreshStandby();
        }
    }
}

void enterReading() {
    currentPage = 1;
    totalPages = 1;
    currentState = STATE_READING;
    gotoReadingPage(1);
}

// 加载并显示第 index 张壁纸 (成功返回 true, 失败返回 false)
bool loadWallpaper(int index) {
    if (!wifi.isConnected()) return false;
    uint8_t* buf = ensureFrameBuf();
    if (!buf) return false;
    size_t frameLen = 48000;
    int total = totalWallpapers;
    if (http.getWallpaperFrame(buf, &frameLen, index, total) && frameLen == 48000) {
        display.showFrame(buf, true);   // 壁纸整屏换图用全屏刷新, 清残影
        totalWallpapers = total;
        Serial.printf("[Wallpaper] showing #%d / %d\n", index, totalWallpapers);
        return true;
    }
    return false;
}

void gotoReadingPage(int page) {
    if (!wifi.isConnected()) return;
    uint8_t* buf = ensureFrameBuf();
    if (!buf) return;
    size_t frameLen = 48000;
    if (http.getReadingFrame(buf, &frameLen, page, readingPortrait) && frameLen == 48000) {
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

        // NOTE: TTS 音频下载已暂停 —— 当前无喇叭, 不播放; 等 8-pin I2S DAC 喇叭接线后启用
        // (服务端仍会生成 tts_url, 只是固件不再下载, 对话响应更快)
        // if (ok && ttsUrl.length() > 0) {
        //     uint8_t* audioBuf = (uint8_t*)ps_malloc(500000);  // up to ~500KB
        //     if (audioBuf) {
        //         size_t audioLen = 500000;
        //         if (http.getTTSData(ttsUrl.c_str(), audioBuf, &audioLen)) {
        //             Serial.printf("[Audio] TTS downloaded: %d bytes (playback TBD)\n", audioLen);
        //         }
        //         free(audioBuf);
        //     }
        // }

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
        enterStandby();
        refreshStandby();
        return;
    }

    if (btn.event == BTN_SHORT_PRESS && btn.key == KEY_SELECT) {
        Serial.println("[State] DIALOG -> RECORDING (next turn)");
        startDialogRecording(true);
    } else if (btn.event == BTN_LONG_PRESS && btn.key == KEY_SELECT) {
        Serial.println("[State] DIALOG -> STANDBY (exit)");
        enterStandby();
        refreshStandby();
    }
}

void handleReading(ButtonState btn) {
    if (btn.event == BTN_LONG_PRESS && btn.key == KEY_SELECT) {
        Serial.println("[State] READING -> STANDBY");
        enterStandby();
        refreshStandby();
    } else if (btn.event == BTN_SHORT_PRESS && btn.key == KEY_RIGHT) {
        if (currentPage < totalPages) gotoReadingPage(currentPage + 1);
    } else if (btn.event == BTN_SHORT_PRESS && btn.key == KEY_LEFT) {
        if (currentPage > 1) gotoReadingPage(currentPage - 1);
    } else if (btn.event == BTN_LONG_PRESS && btn.key == KEY_RIGHT) {
        // 横竖屏切换: 服务端按新方向重新分页, 回到第 1 页
        readingPortrait = !readingPortrait;
        Serial.printf("[Reading] orientation -> %s\n",
                      readingPortrait ? "portrait" : "landscape");
        currentPage = 1;
        totalPages = 1;
        gotoReadingPage(1);
    }
}
