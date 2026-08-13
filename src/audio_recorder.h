#pragma once
#include <Arduino.h>
#include <driver/i2s.h>

// PDM Microphone pins (reTerminal E1001 built-in mic — Seeed wiki confirmed)
// PDM = Pulse Density Modulation, decoded by ESP32-S3 I2S peripheral in PDM mode
#define I2S_MIC_PWR_EN 38   // GPIO38 — MIC power enable (TPS22916 load switch, active HIGH)
#define I2S_MIC_CLK    42   // GPIO42 — PDM_CLK  (R109 in schematic)
#define I2S_MIC_SD     41   // GPIO41 — PDM_DATA (R110 in schematic)

// Audio config
#define SAMPLE_RATE     16000
#define RECORD_SECONDS  10
#define WAV_BUFFER_SIZE (SAMPLE_RATE * RECORD_SECONDS * 2)  // 16-bit mono = 320KB

class AudioRecorder {
public:
    AudioRecorder();
    bool begin();
    bool startRecording();
    bool isRecording();
    bool isDone();
    const uint8_t* getBuffer();
    size_t getSize();
    void reset();

private:
    bool _recording;
    bool _done;
    uint8_t* _buffer;
    size_t _bufferSize;
    size_t _dataSize;
    TaskHandle_t _taskHandle;
    static void _recordTask(void* param);
    void _writeWavHeader();
};