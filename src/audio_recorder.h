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
#define RECORD_SECONDS  20          // 最大录音时长 (VAD 静音检测可提前结束); 20s=640KB PSRAM, 8MB 够用
#define WAV_BUFFER_SIZE (SAMPLE_RATE * RECORD_SECONDS * 2)  // 16-bit mono = 320KB

// VAD (voice activity detection) 参数
#define VAD_MIN_MS      3000        // 最短保护: 开始录音后 3s 内绝不停止 (用户要求, 防"话没说完被截断")
#define VAD_SILENCE_MS  2000        // 连续静音 2s 才判定"说完了" (用户要求, 容忍句中停顿)
#define VAD_MAX_MS      8000        // 全程没检测到语音时的兜底时长 (麦 SNR 太低 VAD 可能误判静音, 不能 3s 就断)
#define VAD_WINDOW_MS   20          // 每 20ms 计算一次 RMS 能量
// ⚠️ VAD 用 AC RMS (窗口内减 DC 偏置后): 本板 PDM ones≈51.9% 产生巨大 DC, 占原始 RMS 99%,
//    直流无听感但淹没语音特征。去 DC 后: 安静 AC rms~15-70, 说话 AC rms 150-1000+ → SNR 恢复。
//    阈值 40: 安静(<70) 与说话(>150) 明显分离; 配合 heardVoice 标志 + 8s 无语音兜底。
#define VAD_RMS_THRESH  40          // AC RMS 阈值 (去 DC 后)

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
