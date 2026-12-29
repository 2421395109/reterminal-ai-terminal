#pragma once
#include <Arduino.h>

// reTerminal E1001 onboard SHT4x (I2C 0x44, shared with PCF8563 RTC)
constexpr uint8_t SHT4X_ADDR     = 0x44;
constexpr int     SHT4X_SDA      = 19;
constexpr int     SHT4X_SCL      = 20;
constexpr uint8_t SHT4X_CMD_HIGH = 0xFD;

// Battery voltage divider (2x divider on GPIO1, enabled via GPIO21)
constexpr int BATTERY_ADC_PIN    = 1;
constexpr int BATTERY_ENABLE_PIN = 21;

struct TelemetrySample {
    bool     sensorOk;
    float    tempC;
    float    humRH;
    uint8_t  battPct;
    uint16_t battMv;
};

class Sensors {
public:
    bool begin();
    TelemetrySample readAll();

private:
    bool _shtPresent = false;
    static uint8_t _crc8(const uint8_t* data, size_t len);
    bool _readSht4x(float& tempC, float& humRH);
    void _readBattery(uint8_t& pct, uint16_t& mv);
};
