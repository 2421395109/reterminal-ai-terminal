#pragma once
#include <Arduino.h>

// reTerminal E1001 button pins
#define PIN_BTN_SELECT  3   // Select button (active-low, pull-up)
#define PIN_BTN_RIGHT   4   // Right button
#define PIN_BTN_LEFT    5   // Left button

enum ButtonEvent {
    BTN_NONE,
    BTN_SHORT_PRESS,    // < 1 second
    BTN_LONG_PRESS      // > 2 seconds
};

class Button {
public:
    Button();
    void begin();
    void update();
    ButtonEvent getEvent();
    bool isAnyPressed();

private:
    unsigned long _pressStart[3];
    bool _wasPressed[3];
    bool _longTriggered[3];
    ButtonEvent _pendingEvent;
    int _pendingPin;
    static const int _pins[3];
};