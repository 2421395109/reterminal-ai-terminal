#pragma once
#include <Arduino.h>

// reTerminal E1001 板载 SHT4x 温湿度传感器
// I2C: SDA=GPIO19, SCL=GPIO20 (与 PCF8563 RTC 共享总线), 地址 0x44
#define SHT4X_ADDR      0x44
#define SHT4X_SDA       19
#define SHT4X_SCL       20
#define SHT4X_CMD_HIGH  0xFD    // 高精度测量 (8.2ms)
#define SHT4X_CMD_MED   0xF6    // 中精度 (4.5ms)
#define SHT4X_CMD_LOW   0xE0    // 低精度 (1.7ms)

class SHT4xSensor {
public:
    bool begin();
    // 返回值: true=读取成功, tempC/humRH 填充. 失败保留原值.
    bool read(float& tempC, float& humRH);
    bool isPresent() { return _present; }

private:
    bool _present = false;
    static uint8_t _crc8(const uint8_t* data, size_t len);
};
