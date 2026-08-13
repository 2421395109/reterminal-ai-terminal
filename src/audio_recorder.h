#pragma once
#include <Arduino.h>
#include "driver/i2s_pdm.h"

// PDM Microphone pins (reTerminal E1001 built-in mic — Seeed wiki confirmed)
// PDM = Pulse Density Modulation, decoded by ESP32-S3 I2S peripheral in PDM mode
#define I2S_MIC_PWR_EN 38   // GPIO38 — MIC power enable (TPS22916 load switch, active HIGH)
#define I2S_MIC_CLK    42   // GPIO42 — PDM_CLK  (R109 in schematic)
#define I2S_MIC_SD     41   // GPIO41 — PDM_DATA (R110 in schematic)

// Audio config
#define SAMPLE_RATE     16000
#define RECORD_SECONDS  10          // 最大录音时长 (VAD 静音检测可提前结束)
#define WAV_BUFFER_SIZE (SAMPLE_RATE * RECORD_SECONDS * 2)  // 16-bit mono = 320KB

// VAD (voice activity detection) 参数
#define VAD_MIN_MS      1000        // 最短保护: 至少录 1s, 防止刚开口被静音误杀
#define VAD_SILENCE_MS  800         // 连续静音 800ms 判定"说完了", 提前结束
#define VAD_WINDOW_MS   20          // 每 20ms 计算一次 RMS 能量
#define VAD_RMS_THRESH  300         // RMS 低于此值视为静音 (实测环境音 rms~1200)

class AudioRecorder {
public:
    AudioRecorder();
    bool begin();
    void end();
    bool isInitialized() const { return _initialized; }
    bool startRecording();
    bool isRecording();
    bool isDone();
    const uint8_t* getBuffer();
    size_t getSize();
    void reset();

private:
    bool _recording;
    bool _done;
    bool _initialized;
    uint8_t* _buffer;
    size_t _bufferSize;
    size_t _dataSize;
    TaskHandle_t _taskHandle;
    i2s_chan_handle_t _rxHandle;
    static void _recordTask(void* param);
    void _writeWavHeader();
};
