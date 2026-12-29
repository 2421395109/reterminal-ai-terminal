#pragma once
#include <Arduino.h>

// reTerminal E1001 3 physical buttons (all RTC GPIOs on ESP32-S3 -> native EXT1 Deep Sleep wakeup)
constexpr int PIN_BTN_SELECT = 3;
constexpr int PIN_BTN_RIGHT  = 4;
constexpr int PIN_BTN_LEFT   = 5;

enum ButtonKey : uint8_t {
    KEY_SELECT = 0,
    KEY_RIGHT  = 1,
    KEY_LEFT   = 2
};

enum ButtonEvent : uint8_t {
    BTN_NONE        = 0,
    BTN_SHORT_PRESS = 1,
    BTN_LONG_PRESS  = 2
};

struct ButtonAction {
    uint8_t key;
    uint8_t event;
};

class Buttons {
public:
    void begin();
    ButtonAction poll();
    bool isAnyPressed() const;

private:
    static constexpr int PINS[3] = {PIN_BTN_SELECT, PIN_BTN_RIGHT, PIN_BTN_LEFT};
    unsigned long _pressStart[3] = {0, 0, 0};
    bool _wasPressed[3] = {false, false, false};
    bool _longFired[3]  = {false, false, false};
};
