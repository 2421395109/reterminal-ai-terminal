#include "sensor.h"
#include <Wire.h>

bool SHT4xSensor::begin() {
    Wire.begin(SHT4X_SDA, SHT4X_SCL);
    Wire.setClock(100000);  // SHT4x 支持 1MHz, 100kHz 更稳

    // 探测: 发高精度测量命令, 等 10ms, 尝试读 6 字节
    Wire.beginTransmission(SHT4X_ADDR);
    Wire.write(SHT4X_CMD_HIGH);
    uint8_t err = Wire.endTransmission();
    if (err != 0) {
        Serial.printf("[SHT4x] probe failed (I2C err=%d)\n", err);
        _present = false;
        return false;
    }
    delay(10);
    uint8_t buf[6];
    size_t n = Wire.requestFrom((int)SHT4X_ADDR, 6);
    if (n != 6) {
        Serial.printf("[SHT4x] probe read %d bytes (expected 6)\n", n);
        _present = false;
        return false;
    }
    for (int i = 0; i < 6; i++) buf[i] = Wire.read();
    _present = true;
    Serial.println("[SHT4x] present on I2C 0x44 (SDA=19 SCL=20)");
    return true;
}

uint8_t SHT4xSensor::_crc8(const uint8_t* data, size_t len) {
    // SHT4x CRC-8: poly 0x31, init 0xFF
    uint8_t crc = 0xFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x80) ? (crc << 1) ^ 0x31 : (crc << 1);
        }
    }
    return crc;
}

bool SHT4xSensor::read(float& tempC, float& humRH) {
    if (!_present) return false;

    Wire.beginTransmission(SHT4X_ADDR);
    Wire.write(SHT4X_CMD_HIGH);
    if (Wire.endTransmission() != 0) return false;

    delay(10);  // high precision measurement ~8.2ms

    uint8_t buf[6];
    size_t n = Wire.requestFrom((int)SHT4X_ADDR, 6);
    if (n != 6) return false;
    for (int i = 0; i < 6; i++) buf[i] = Wire.read();

    // CRC 校验 (温度 2 字节 + 湿度 2 字节)
    if (_crc8(buf, 2) != buf[2]) {
        Serial.println("[SHT4x] temp CRC fail");
        return false;
    }
    if (_crc8(buf + 3, 2) != buf[5]) {
        Serial.println("[SHT4x] hum CRC fail");
        return false;
    }

    uint16_t rawT = ((uint16_t)buf[0] << 8) | buf[1];
    uint16_t rawH = ((uint16_t)buf[3] << 8) | buf[4];

    tempC = -45.0f + 175.0f * rawT / 65535.0f;
    humRH = -6.0f + 125.0f * rawH / 65535.0f;
    if (humRH < 0) humRH = 0;
    if (humRH > 100) humRH = 100;

    Serial.printf("[SHT4x] %.1f°C %.0f%%RH\n", tempC, humRH);
    return true;
}
