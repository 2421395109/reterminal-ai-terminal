#include "audio_recorder.h"

AudioRecorder::AudioRecorder()
    : _recording(false), _done(false), _initialized(false), _buffer(nullptr),
      _bufferSize(WAV_BUFFER_SIZE + 44), _dataSize(0), _taskHandle(nullptr), _i2s(nullptr) {}

bool AudioRecorder::begin() {
    if (_initialized) return true;

    _buffer = (uint8_t*)ps_malloc(_bufferSize);
    if (!_buffer) {
        Serial.println("[AudioRecorder] PSRAM alloc failed!");
        return false;
    }

    // Step 1: power up the onboard PDM microphone via TPS22916 load switch
    pinMode(I2S_MIC_PWR_EN, OUTPUT);
    digitalWrite(I2S_MIC_PWR_EN, HIGH);
    delay(50);  // give the LDO and PDM decimation filter time to start up

    // Step 2: configure I2S in PDM RX mode via ESP_I2S (new driver, 与 ESP-SR 统一)
    _i2s = new I2SClass(I2S_NUM_0);
    _i2s->setPinsPdmRx(I2S_MIC_CLK, I2S_MIC_SD);
    if (!_i2s->begin(I2S_MODE_PDM_RX, SAMPLE_RATE,
                     I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO,
                     I2S_STD_SLOT_RIGHT)) {
        Serial.println("[AudioRecorder] I2S PDM RX init failed");
        delete _i2s;
        _i2s = nullptr;
        return false;
    }
    _i2s->setTimeout(1000);

    // Step 3: warm up — discard a few buffers so the PDM filter settles
    uint8_t dummy[512];
    _i2s->readBytes((char*)dummy, sizeof(dummy));
    _i2s->readBytes((char*)dummy, sizeof(dummy));
    _i2s->readBytes((char*)dummy, sizeof(dummy));

    _initialized = true;
    Serial.println("[AudioRecorder] PDM mic initialized (PWR=38 CLK=42 DATA=41)");
    return true;
}

void AudioRecorder::end() {
    if (!_initialized) return;
    if (_recording) {
        Serial.println("[AudioRecorder] busy: cannot uninit while recording");
        return;
    }

    if (_i2s) {
        _i2s->end();
        delete _i2s;
        _i2s = nullptr;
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
        size_t actuallyRead = self->_i2s->readBytes((char*)(dataPtr + bytesRead), toRead);
        if (actuallyRead == 0) break;  // timeout/error guard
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
