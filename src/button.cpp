#include "button.h"

const int Button::_pins[3] = {PIN_BTN_SELECT, PIN_BTN_RIGHT, PIN_BTN_LEFT};

Button::Button() : _pendingEvent(BTN_NONE), _pendingPin(-1) {
    for (int i = 0; i < 3; i++) {
        _pressStart[i] = 0;
        _wasPressed[i] = false;
        _longTriggered[i] = false;
    }
}

void Button::begin() {
    for (int i = 0; i < 3; i++) {
        pinMode(_pins[i], INPUT_PULLUP);
    }
    Serial.println("[Button] Initialized");
}

void Button::update() {
    _pendingEvent = BTN_NONE;
    _pendingPin = -1;

    for (int i = 0; i < 3; i++) {
        bool pressed = (digitalRead(_pins[i]) == LOW);

        if (pressed && !_wasPressed[i]) {
            // Press started
            _pressStart[i] = millis();
            _longTriggered[i] = false;
        }

        if (pressed && _wasPressed[i] && !_longTriggered[i]) {
            // Check for long press
            if (millis() - _pressStart[i] > 2000) {
                _longTriggered[i] = true;
                _pendingEvent = BTN_LONG_PRESS;
                _pendingPin = _pins[i];
            }
        }

        if (!pressed && _wasPressed[i]) {
            // Released
            if (!_longTriggered[i] && millis() - _pressStart[i] > 50) {
                // Short press (debounced)
                _pendingEvent = BTN_SHORT_PRESS;
                _pendingPin = _pins[i];
            }
        }

        _wasPressed[i] = pressed;
    }
}

ButtonEvent Button::getEvent() {
    return _pendingEvent;
}

bool Button::isAnyPressed() {
    for (int i = 0; i < 3; i++) {
        if (digitalRead(_pins[i]) == LOW) return true;
    }
    return false;
}