#include "audio_recorder.h"

AudioRecorder::AudioRecorder()
    : _recording(false), _done(false), _initialized(false), _buffer(nullptr),
      _bufferSize(WAV_BUFFER_SIZE + 44), _dataSize(0), _taskHandle(nullptr), _rxHandle(nullptr) {}

bool AudioRecorder::begin() {
    if (_initialized) return true;

    _buffer = (uint8_t*)ps_malloc(_bufferSize);
    if (!_buffer) {
        Serial.println("[AudioRecorder] PSRAM alloc failed!");
        return false;
    }

    // Step 1: power up the onboard PDM microphone via TPS22916 load switch
    // NOTE: 官方示例 E1001: SD_EN=GPIO16 (非39!), 与麦分属不同设备; 先拉高 SD_EN 再初始化麦
    pinMode(16, OUTPUT);
    digitalWrite(16, HIGH);
    delay(10);
    pinMode(I2S_MIC_PWR_EN, OUTPUT);
    digitalWrite(I2S_MIC_PWR_EN, HIGH);
    delay(50);  // give the LDO and PDM decimation filter time to start up

    // Step 2: configure PDM RX via native ESP-IDF 5.x API (Seeed cookbook 参数)
    // dn_sample_mode=16 倍下采样 (ESP_I2S 默认 8 倍, PDM 时钟不匹配板载麦), amplify_num=4 放大弱信号
    i2s_chan_config_t chanCfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chanCfg.dma_desc_num  = 8;
    chanCfg.dma_frame_num = 512;
    chanCfg.auto_clear    = true;

    if (i2s_new_channel(&chanCfg, nullptr, &_rxHandle) != ESP_OK) {
        Serial.println("[AudioRecorder] i2s_new_channel failed");
        return false;
    }

    i2s_pdm_rx_config_t pdmCfg = {};
    pdmCfg.clk_cfg  = I2S_PDM_RX_CLK_DEFAULT_CONFIG(SAMPLE_RATE);
    pdmCfg.clk_cfg.dn_sample_mode = I2S_PDM_DSR_16S;  // 16x 下采样 (与 legacy 一致)
    pdmCfg.slot_cfg = I2S_PDM_RX_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
    // NOTE: ESP32-S3 无 PDM HP filter (SOC_I2S_SUPPORTS_PDM_RX_HP_FILTER=0), 无 amplify_num 字段
    pdmCfg.gpio_cfg.clk = (gpio_num_t)I2S_MIC_CLK;
    pdmCfg.gpio_cfg.din = (gpio_num_t)I2S_MIC_SD;
    pdmCfg.gpio_cfg.invert_flags.clk_inv = false;

    if (i2s_channel_init_pdm_rx_mode(_rxHandle, &pdmCfg) != ESP_OK) {
        Serial.println("[AudioRecorder] i2s_channel_init_pdm_rx_mode failed");
        i2s_del_channel(_rxHandle);
        _rxHandle = nullptr;
        return false;
    }
    if (i2s_channel_enable(_rxHandle) != ESP_OK) {
        Serial.println("[AudioRecorder] i2s_channel_enable failed");
        i2s_del_channel(_rxHandle);
        _rxHandle = nullptr;
        return false;
    }

    // Step 3: warm up — discard a few buffers so the PDM filter settles
    uint8_t dummy[512];
    size_t got = 0;
    for (int i = 0; i < 3; i++) {
        i2s_channel_read(_rxHandle, dummy, sizeof(dummy), &got, pdMS_TO_TICKS(500));
    }

    _initialized = true;
    Serial.println("[AudioRecorder] PDM mic initialized (native API, 16x dsr, amp=4)");
    return true;
}

void AudioRecorder::end() {
    if (!_initialized) return;
    if (_recording) {
        Serial.println("[AudioRecorder] busy: cannot uninit while recording");
        return;
    }

    if (_rxHandle) {
        i2s_channel_disable(_rxHandle);
        i2s_del_channel(_rxHandle);
        _rxHandle = nullptr;
    }
    _initialized = false;
    Serial.println("[AudioRecorder] PDM mic driver released");
}

void AudioRecorder::_recordTask(void* param) {
    AudioRecorder* self = (AudioRecorder*)param;
    size_t bytesRead = 0;
    size_t totalBytes = self->_bufferSize - 44; // Reserve space for WAV header

    // Skip WAV header for now
    uint8_t* dataPtr = self->_buffer + 44;

    // VAD state
    const size_t windowBytes = VAD_WINDOW_MS * SAMPLE_RATE * 2 / 1000;  // 20ms * 16k * 2B
    const size_t minBytes = VAD_MIN_MS * SAMPLE_RATE * 2 / 1000;        // 1s minimum
    unsigned long lastVoiceMs = millis();

    // Adaptive noise baseline: sample the first 300ms to estimate ambient RMS,
    // then speech threshold = max(static floor, baseline * 1.5).
    const size_t baseBytes = 300 * SAMPLE_RATE * 2 / 1000;
    double baselineSqSum = 0;
    size_t baselineSamples = 0;

    while (bytesRead < totalBytes) {
        size_t toRead = min((size_t)512, totalBytes - bytesRead);
        size_t actuallyRead = 0;
        esp_err_t err = i2s_channel_read(self->_rxHandle, dataPtr + bytesRead, toRead, &actuallyRead, pdMS_TO_TICKS(1000));
        if (err != ESP_OK || actuallyRead == 0) break;  // timeout/error guard
        bytesRead += actuallyRead;

        // VAD: compute RMS over the latest window, detect end-of-speech silence
        if (bytesRead >= windowBytes) {
            const int16_t* window = (const int16_t*)(dataPtr + bytesRead - windowBytes);
            size_t n = windowBytes / 2;
            int64_t sumSq = 0;
            for (size_t i = 0; i < n; i++) {
                int32_t v = window[i];
                sumSq += (int64_t)v * v;
            }
            double rms = sqrt((double)sumSq / n);

            // Collect baseline during first 300ms (before speech typically starts)
            if (bytesRead <= baseBytes) {
                baselineSqSum += rms * rms;
                baselineSamples++;
                lastVoiceMs = millis();  // don't trigger silence during baseline
                continue;
            }
            double baseline = baselineSamples ? sqrt(baselineSqSum / baselineSamples) : 0;
            double thresh = baseline * 1.5;
            if (thresh < VAD_RMS_THRESH) thresh = VAD_RMS_THRESH;

            if (rms >= thresh) {
                lastVoiceMs = millis();  // heard speech
            } else if (bytesRead >= minBytes &&
                       (millis() - lastVoiceMs) >= VAD_SILENCE_MS) {
                // 1s minimum met AND 800ms of continuous silence -> done speaking
                Serial.printf("[Rec] VAD end: %.2fs (baseline=%.0f thresh=%.0f)\n",
                              bytesRead / (double)(SAMPLE_RATE * 2), baseline, thresh);
                break;
            }
        }
    }

    self->_dataSize = bytesRead + 44;
    self->_writeWavHeader();
    self->_done = true;
    self->_recording = false;
    self->_taskHandle = nullptr;
    vTaskDelete(NULL);
}

bool AudioRecorder::startRecording() {
    if (_recording || _done) return false;

    _recording = true;
    _done = false;
    _dataSize = 0;

    xTaskCreatePinnedToCore(
        _recordTask, "rec", 8192, this, 1, &_taskHandle, 1
    );

    return true;
}

bool AudioRecorder::isRecording() { return _recording; }
bool AudioRecorder::isDone() { return _done; }

const uint8_t* AudioRecorder::getBuffer() { return _buffer; }
size_t AudioRecorder::getSize() { return _dataSize; }

void AudioRecorder::reset() {
    if (_recording) {
        // Can't stop mid-recording safely
        return;
    }
    _done = false;
    _dataSize = 0;
}

void AudioRecorder::_writeWavHeader() {
    // WAV header (44 bytes)
    uint32_t dataSize = _dataSize - 44;
    uint32_t sampleRate = SAMPLE_RATE;
    uint16_t bitsPerSample = 16;
    uint16_t numChannels = 1;

    memcpy(_buffer, "RIFF", 4);
    uint32_t fileSize = _dataSize - 8;
    memcpy(_buffer + 4, &fileSize, 4);
    memcpy(_buffer + 8, "WAVE", 4);
    memcpy(_buffer + 12, "fmt ", 4);
    uint32_t fmtSize = 16;
    memcpy(_buffer + 16, &fmtSize, 4);
    uint16_t audioFormat = 1; // PCM
    memcpy(_buffer + 20, &audioFormat, 2);
    memcpy(_buffer + 22, &numChannels, 2);
    memcpy(_buffer + 24, &sampleRate, 4);
    uint32_t byteRate = sampleRate * numChannels * bitsPerSample / 8;
    memcpy(_buffer + 28, &byteRate, 4);
    uint16_t blockAlign = numChannels * bitsPerSample / 8;
    memcpy(_buffer + 32, &blockAlign, 2);
    memcpy(_buffer + 34, &bitsPerSample, 2);
    memcpy(_buffer + 36, "data", 4);
    memcpy(_buffer + 40, &dataSize, 4);
}
