#include "wakeword.h"

#include "ESP_I2S.h"
#include "ESP_SR.h"

// 唤醒词监听使用内置 PDM 麦克风，和录音器复用同一组引脚。
#define WAKE_MIC_PWR_EN 38
#define WAKE_MIC_CLK    42
#define WAKE_MIC_DATA   41
#define WAKE_SAMPLE_RATE 16000

// ESP_SR 只负责唤醒，不启用 MultiNet 命令识别；空命令列表即可。
static const sr_cmd_t wake_commands[1] = {{0, ""}};

static I2SClass wake_i2s;
static bool wake_running = false;

volatile bool wakewordDetected = false;

extern void beepSingle();

static void onWakeEvent(sr_event_t event, int command_id, int phrase_id) {
    (void)command_id;
    (void)phrase_id;

    if (event == SR_EVENT_WAKEWORD) {
        // 按要求在回调里给一个确认音，再让主循环安全地切状态。
        beepSingle();
        wakewordDetected = true;
    } else if (event == SR_EVENT_TIMEOUT) {
        ESP_SR.setMode(SR_MODE_WAKEWORD);
    }
}

bool wakewordBegin() {
    if (wake_running) return true;

    // 唤醒词监听使用内置 PDM 麦克风，和录音器复用同一组引脚。
    // 官方示例: E1001 SD_EN=GPIO16, MIC_PWR_EN=GPIO38
    pinMode(16, OUTPUT);
    digitalWrite(16, HIGH);
    pinMode(WAKE_MIC_PWR_EN, OUTPUT);
    digitalWrite(WAKE_MIC_PWR_EN, HIGH);
    delay(50);

    wake_i2s.setPinsPdmRx(WAKE_MIC_CLK, WAKE_MIC_DATA);
    if (!wake_i2s.begin(I2S_MODE_PDM_RX, WAKE_SAMPLE_RATE,
                        I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO,
                        I2S_STD_SLOT_LEFT)) {   // ⚠️ 必须 LEFT: 与录音路径(audio_recorder)一致; RIGHT 采错时隙导致唤醒词永远不触发 (2026-08-14)
        Serial.println("[WakeWord] I2S PDM RX init failed");
        return false;
    }
    wake_i2s.setTimeout(1000);

    ESP_SR.onEvent(onWakeEvent);
    if (!ESP_SR.begin(wake_i2s, wake_commands, 0, SR_CHANNELS_MONO,
                      SR_MODE_WAKEWORD, "M")) {
        Serial.println("[WakeWord] ESP_SR.begin failed");
        wake_i2s.end();
        return false;
    }

    wakewordDetected = false;
    wake_running = true;
    Serial.println("[WakeWord] listening for wn9_nihaoxiaozhi");
    return true;
}

void wakewordEnd() {
    if (!wake_running) return;

    ESP_SR.end();
    wake_i2s.end();
    wake_running = false;
    wakewordDetected = false;
    Serial.println("[WakeWord] stopped");
}

bool wakewordIsRunning() {
    return wake_running;
}
