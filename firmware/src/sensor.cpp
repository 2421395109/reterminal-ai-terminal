#include "sensor.h"
#include <Wire.h>

bool Sensors::begin() {
    pinMode(BATTERY_ENABLE_PIN, OUTPUT);
    digitalWrite(BATTERY_ENABLE_PIN, LOW);

    Wire.begin(SHT4X_SDA, SHT4X_SCL);
    Wire.setClock(100000);

    Wire.beginTransmission(SHT4X_ADDR);
    Wire.write(SHT4X_CMD_HIGH);
    if (Wire.endTransmission() != 0) {
        _shtPresent = false;
        return false;
    }
    delay(10);
    if (Wire.requestFrom((int)SHT4X_ADDR, 6) != 6) {
        _shtPresent = false;
        return false;
    }
    for (int i = 0; i < 6; i++) (void)Wire.read();
    _shtPresent = true;
    return true;
}

uint8_t Sensors::_crc8(const uint8_t* data, size_t len) {
    uint8_t crc = 0xFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

bool Sensors::_readSht4x(float& tempC, float& humRH) {
    if (!_shtPresent) return false;
    Wire.beginTransmission(SHT4X_ADDR);
    Wire.write(SHT4X_CMD_HIGH);
    if (Wire.endTransmission() != 0) return false;
    delay(10);

    uint8_t buf[6];
    if (Wire.requestFrom((int)SHT4X_ADDR, 6) != 6) return false;
    for (int i = 0; i < 6; i++) buf[i] = Wire.read();

    if (_crc8(buf, 2) != buf[2] || _crc8(buf + 3, 2) != buf[5]) return false;

    uint16_t rawT = ((uint16_t)buf[0] << 8) | buf[1];
    uint16_t rawH = ((uint16_t)buf[3] << 8) | buf[4];
    tempC = -45.0f + 175.0f * rawT / 65535.0f;
    humRH = -6.0f + 125.0f * rawH / 65535.0f;
    if (humRH < 0.0f) humRH = 0.0f;
    if (humRH > 100.0f) humRH = 100.0f;
    return true;
}

void Sensors::_readBattery(uint8_t& pct, uint16_t& mv) {
    digitalWrite(BATTERY_ENABLE_PIN, HIGH);
    delay(5);
    analogReadResolution(12);
    analogSetPinAttenuation(BATTERY_ADC_PIN, ADC_11db);
    int rawMv = analogReadMilliVolts(BATTERY_ADC_PIN);
    digitalWrite(BATTERY_ENABLE_PIN, LOW);

    mv = (uint16_t)(rawMv * 2);
    float v = mv / 1000.0f;
    int p = (int)((v - 3.0f) / (4.2f - 3.0f) * 100.0f);
    if (p < 0) p = 0;
    if (p > 100) p = 100;
    pct = (uint8_t)p;
}

TelemetrySample Sensors::readAll() {
    TelemetrySample s{};
    s.sensorOk = _readSht4x(s.tempC, s.humRH);
    _readBattery(s.battPct, s.battMv);
    return s;
}
