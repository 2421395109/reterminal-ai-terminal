#include "audio_player.h"
#include <driver/i2s.h>

AudioPlayer::AudioPlayer() : _playing(false) {}

bool AudioPlayer::begin() {
    i2s_config_t i2sConfig = {
        .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
        .sample_rate = 16000,
        .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
        .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count = 8,
        .dma_buf_len = 512,
        .use_apll = false,
        .tx_desc_auto_clear = true,
        .fixed_mclk = 0
    };

    i2s_pin_config_t pinConfig = {
        .bck_io_num = I2S_SPK_BCLK,
        .ws_io_num = I2S_SPK_LRCK,
        .data_out_num = I2S_SPK_DOUT,
        .data_in_num = I2S_PIN_NO_CHANGE
    };

    i2s_driver_install(I2S_NUM_1, &i2sConfig, 0, NULL);
    i2s_set_pin(I2S_NUM_1, &pinConfig);

    Serial.println("[AudioPlayer] Initialized");
    return true;
}

bool AudioPlayer::play(const uint8_t* data, size_t len) {
    if (_playing) return false;

    // Skip WAV header (44 bytes), play raw PCM
    const uint8_t* pcmData = data + 44;
    size_t pcmLen = len - 44;

    if (pcmLen <= 0) return false;

    _playing = true;
    size_t bytesWritten = 0;
    i2s_write(I2S_NUM_1, pcmData, pcmLen, &bytesWritten, portMAX_DELAY);
    i2s_zero_dma_buffer(I2S_NUM_1);
    _playing = false;

    return bytesWritten == pcmLen;
}

bool AudioPlayer::isPlaying() { return _playing; }

void AudioPlayer::stop() {
    i2s_zero_dma_buffer(I2S_NUM_1);
    _playing = false;
}