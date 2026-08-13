#include "audio_player.h"

AudioPlayer::AudioPlayer() : _playing(false), _i2s(nullptr) {}

bool AudioPlayer::begin() {
    if (_i2s) return true;

    // I2S TX via ESP_I2S (new driver, 与 ESP-SR/recorder 统一, 避免 legacy 冲突)
    _i2s = new I2SClass(I2S_NUM_1);
    _i2s->setPins(I2S_SPK_BCLK, I2S_SPK_LRCK, I2S_SPK_DOUT);
    if (!_i2s->begin(I2S_MODE_STD, 16000, I2S_DATA_BIT_WIDTH_16BIT,
                     I2S_SLOT_MODE_MONO, I2S_STD_SLOT_LEFT)) {
        Serial.println("[AudioPlayer] I2S STD TX init failed");
        delete _i2s;
        _i2s = nullptr;
        return false;
    }

    Serial.println("[AudioPlayer] Initialized");
    return true;
}

bool AudioPlayer::play(const uint8_t* data, size_t len) {
    if (!_i2s || _playing) return false;

    // Skip WAV header (44 bytes), play raw PCM
    const uint8_t* pcmData = data + 44;
    size_t pcmLen = len - 44;

    if (pcmLen <= 0) return false;

    _playing = true;
    size_t written = _i2s->write(pcmData, pcmLen);
    _playing = false;

    return written == pcmLen;
}

bool AudioPlayer::isPlaying() { return _playing; }

void AudioPlayer::stop() {
    _playing = false;
}