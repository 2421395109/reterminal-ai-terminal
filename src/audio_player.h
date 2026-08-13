#pragma once
#include <Arduino.h>

// I2S Speaker pins (8-pin expansion port)
// TODO: Confirm exact pins, currently placeholder
#define I2S_SPK_BCLK  15
#define I2S_SPK_LRCK  16
#define I2S_SPK_DOUT  17

class AudioPlayer {
public:
    AudioPlayer();
    bool begin();
    bool play(const uint8_t* data, size_t len);
    bool isPlaying();
    void stop();

private:
    bool _playing;
};