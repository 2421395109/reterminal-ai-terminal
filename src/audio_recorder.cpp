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

    // Adaptive noise baseline: take the MINIMUM rms over the first 600ms window.
    // ⚠️ 蜂鸣器与板载麦邻近, 提示音余音可持续 ~500ms (rms 2万+ 衰减到 1300);
    //    用"平均值"会把它采进基线 → 阈值虚高 → 说话被当静音 → VAD 1s 就提前结束。
    //    用"最小值"则只要窗口内有安静瞬间就采到真实底噪 (~1150), 免疫余音/瞬时噪声。
    const size_t baseBytes = 600 * SAMPLE_RATE * 2 / 1000;
    const size_t maxSilenceBytes = VAD_MAX_MS * SAMPLE_RATE * 2 / 1000;  // 无语音兜底时长
    double baseMin = 1e9;
    double baseRms = 0;   // 最终基线 (VAD 阈值 + 增益系数都用它)
    bool heardVoice = false;  // 是否检测到过语音 — 没检测到就按 maxSilence 兜底, 绝不 3s 截断

    while (bytesRead < totalBytes) {
        size_t toRead = min((size_t)512, totalBytes - bytesRead);
        size_t actuallyRead = 0;
        esp_err_t err = i2s_channel_read(self->_rxHandle, dataPtr + bytesRead, toRead, &actuallyRead, pdMS_TO_TICKS(1000));
        if (err != ESP_OK || actuallyRead == 0) break;  // timeout/error guard
        bytesRead += actuallyRead;

        // VAD: compute AC RMS over the latest window (subtract DC offset!).
        // ⚠️ 本板 PDM 位流 ones≈51.9% 不对称 → 解码输出巨大 DC 偏置 (~1290 原始 / ~3980 增益后),
        //    占 RMS 99%: 直流人耳听不见、STT 可忽略, 但把 RMS 虚高 10 倍 → 语音特征被淹没,
        //    VAD 阈值怎么调都卡不准 (说话 1235 vs "底噪"1252 只有 0.4dB, 实为 DC vs DC+语音)。
        //    真实声学底噪 AC rms 仅 ~485(增益后), 说话段 500-1000+ → 减去 DC 后 SNR 恢复 ~15dB。
        if (bytesRead >= windowBytes) {
            const int16_t* window = (const int16_t*)(dataPtr + bytesRead - windowBytes);
            size_t n = windowBytes / 2;
            int64_t sum = 0;
            for (size_t i = 0; i < n; i++) sum += window[i];
            double mean = (double)sum / n;          // 窗口 DC 偏置
            int64_t sumSq = 0;
            for (size_t i = 0; i < n; i++) {
                double d = (double)window[i] - mean; // 去 DC
                sumSq += (int64_t)(d * d);
            }
            double rms = sqrt((double)sumSq / n);   // AC RMS (真实声学能量)

            // Track min-rms baseline during first 600ms (immune to buzzer tail / transient noise)
            if (bytesRead <= baseBytes) {
                if (rms < baseMin) baseMin = rms;
                lastVoiceMs = millis();  // don't trigger silence during baseline
                continue;
            }
            baseRms = (baseMin < 1e8) ? baseMin : 0;
            // ⚠️ 自适应基线不可全信: 蜂鸣余音/说话声会污染 min (实测污染后 ~2000+), 
            // 导致阈值虚高 → 说话被当静音 → 3s 保护一到就截断, 但文件里声音其实清晰。
            // 修复: 以绝对阈值 VAD_RMS_THRESH(1300) 为主导; 仅当基线干净(<1200)时才微调。
            double thresh = VAD_RMS_THRESH;
            if (baseRms > 0 && baseRms < 1200) {
                double adaptive = baseRms * 1.15;
                if (adaptive > thresh) thresh = adaptive;
            }

            if (rms >= thresh) {
                heardVoice = true;
                lastVoiceMs = millis();  // heard speech
            } else if (heardVoice && bytesRead >= minBytes &&
                       (millis() - lastVoiceMs) >= VAD_SILENCE_MS) {
                // 说过话: 说完停顿 2s -> 结束
                Serial.printf("[Rec] VAD end: %ums (baseline=%d thresh=%d)\n",
                              (unsigned)(bytesRead * 1000 / (SAMPLE_RATE * 2)),
                              (int)baseRms, (int)thresh);
                break;
            } else if (!heardVoice && bytesRead >= maxSilenceBytes) {
                // 全程没检测到语音 (麦 SNR 太低 VAD 可能一直判静音): 录满兜底时长结束, 不 3s 截断
                Serial.printf("[Rec] no-voice max: %ums (baseline=%d thresh=%d)\n",
                              (unsigned)(bytesRead * 1000 / (SAMPLE_RATE * 2)),
                              (int)baseRms, (int)thresh);
                break;
            }
        }
    }

    self->_dataSize = bytesRead + 44;

    // 软件增益放大 (v3): 先去除 DC 偏置, 再按 AC 底噪自适应放大。
    // ⚠️ 本板 PDM ones≈51.9% → 解码带 ~1290 直流偏置 (占原始 RMS 99%): 
    //    直流人耳听不见、STT 可忽略, 但会占满幅值/让 RMS 虚高。必须先减掉再放大,
    //    否则放大后 DC 也放大, 动态范围被 DC 吃掉。输出为纯 AC 信号 (无 DC)。
    if (self->_dataSize > 44) {
        size_t nSamples = (self->_dataSize - 44) / 2;
        int16_t* pcm = (int16_t*)(self->_buffer + 44);

        // 1) DC 偏置估计 = 整段样本均值 (语音 AC 对称, 均值即 DC)
        int64_t sumAll = 0;
        for (size_t i = 0; i < nSamples; i++) sumAll += pcm[i];
        double dc = (double)sumAll / nSamples;

        // 2) 增益系数: base = AC 底噪基线 (去 DC 后 ~15-70), 说话 AC ~160-320(增益前)
        double base = baseRms;
        const double TARGET_RMS = 4000.0;   // AC 目标 (说话 AC 抬到 ~2000-4000)
        const float MAX_GAIN = 12.0f;
        float gain = 1.0f;
        if (base > 0 && base < 2000) {
            gain = TARGET_RMS / base;
            if (gain > MAX_GAIN) gain = MAX_GAIN;
        }
        for (size_t i = 0; i < nSamples; i++) {
            double v = ((double)pcm[i] - dc) * gain;   // 去 DC + 放大 (1x 时仅去 DC)
            if (v > 32767) v = 32767;
            else if (v < -32768) v = -32768;
            pcm[i] = (int16_t)v;
        }
        Serial.printf("[Rec] gain applied: %d.%dx (dc=%.0f baseline=%d)\n",
                      (int)gain, (int)(gain * 10) % 10, dc, (int)base);
    }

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
        _recordTask, "rec", 16384, this, 1, &_taskHandle, 1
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
