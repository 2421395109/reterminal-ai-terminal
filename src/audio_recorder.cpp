#include "audio_recorder.h"

AudioRecorder::AudioRecorder()
    : _recording(false), _done(false), _buffer(nullptr),
      _bufferSize(WAV_BUFFER_SIZE + 44), _dataSize(0), _taskHandle(nullptr) {}

bool AudioRecorder::begin() {
    _buffer = (uint8_t*)ps_malloc(_bufferSize);
    if (!_buffer) {
        Serial.println("[AudioRecorder] PSRAM alloc failed!");
        return false;
    }

    // Step 1: power up the onboard PDM microphone via TPS22916 load switch
    pinMode(I2S_MIC_PWR_EN, OUTPUT);
    digitalWrite(I2S_MIC_PWR_EN, HIGH);
    delay(50);  // give the LDO and PDM decimation filter time to start up

    // Step 2: configure I2S in PDM RX mode for the built-in PDM mic
    // E1001 onboard mic is PDM (Pulse Density Modulation), decoded by the
    // ESP32-S3 I2S peripheral in PDM mode (Seeed wiki: PDM_CLK=GPIO42, PDM_DATA=GPIO41)
    i2s_config_t i2sConfig = {
        .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX | I2S_MODE_PDM),
        .sample_rate = SAMPLE_RATE,
        .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
        .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count = 8,
        .dma_buf_len = 512,
        .use_apll = false,
        .tx_desc_auto_clear = false,
        .fixed_mclk = 0
    };

    // PDM mode: BCK unused, WS pin carries PDM clock (GPIO42), SD = PDM data (GPIO41)
    i2s_pin_config_t pinConfig = {
        .bck_io_num = I2S_PIN_NO_CHANGE,
        .ws_io_num = I2S_MIC_CLK,
        .data_out_num = I2S_PIN_NO_CHANGE,
        .data_in_num = I2S_MIC_SD
    };

    i2s_driver_install(I2S_NUM_0, &i2sConfig, 0, NULL);
    i2s_set_pin(I2S_NUM_0, &pinConfig);
    i2s_set_pdm_rx_down_sample(I2S_NUM_0, I2S_PDM_DSR_16S);

    // Step 3: warm up — discard a few DMA buffers so the PDM filter settles
    uint8_t dummy[512];
    size_t read = 0;
    for (int i = 0; i < 3; i++) {
        i2s_read(I2S_NUM_0, dummy, sizeof(dummy), &read, pdMS_TO_TICKS(500));
    }
    i2s_zero_dma_buffer(I2S_NUM_0);

    Serial.println("[AudioRecorder] PDM mic initialized (PWR=38 CLK=42 DATA=41)");
    return true;
}

void AudioRecorder::_recordTask(void* param) {
    AudioRecorder* self = (AudioRecorder*)param;
    size_t bytesRead = 0;
    size_t totalBytes = self->_bufferSize - 44; // Reserve space for WAV header

    // Skip WAV header for now
    uint8_t* dataPtr = self->_buffer + 44;

    while (bytesRead < totalBytes) {
        size_t toRead = min((size_t)512, totalBytes - bytesRead);
        size_t actuallyRead = 0;
        i2s_read(I2S_NUM_0, dataPtr + bytesRead, toRead, &actuallyRead, portMAX_DELAY);
        bytesRead += actuallyRead;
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