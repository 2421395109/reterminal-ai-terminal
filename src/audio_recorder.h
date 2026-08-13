#pragma once
#include <Arduino.h>
#include <driver/i2s.h>

// I2S Microphone pins (reTerminal E1001 built-in mic)
// TODO: Confirm exact pins from schematic
#define I2S_MIC_SCK   41
#define I2S_MIC_WS    42
#define I2S_MIC_SD    2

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