#pragma once
#include <Arduino.h>

// reTerminal E1001 button pins
#define PIN_BTN_SELECT  3   // KEY0: Select (active-low, pull-up)
#define PIN_BTN_RIGHT   4   // KEY1: Right
#define PIN_BTN_LEFT    5   // KEY2: Left

enum ButtonKey {
    KEY_NONE = -1,
    KEY_SELECT = 0,
    KEY_RIGHT = 1,
    KEY_LEFT = 2
};

enum ButtonEvent {
    BTN_NONE,
    BTN_SHORT_PRESS,    // < 1 second
    BTN_LONG_PRESS      // > 2 seconds
};

struct ButtonState {
    ButtonKey key;
    ButtonEvent event;
};

class Button {
public:
    Button();
    void begin();
    void update();
    ButtonState getState();
    bool isAnyPressed();

private:
    unsigned long _pressStart[3];
    bool _wasPressed[3];
    bool _longTriggered[3];
    ButtonState _pending;
    static const int _pins[3];
};