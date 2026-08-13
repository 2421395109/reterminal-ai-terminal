#include "button.h"

const int Button::_pins[3] = {PIN_BTN_SELECT, PIN_BTN_RIGHT, PIN_BTN_LEFT};

Button::Button() {
    _pending = {KEY_NONE, BTN_NONE};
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
    Serial.println("[Button] Initialized (SELECT/RIGHT/LEFT)");
}

void Button::update() {
    _pending = {KEY_NONE, BTN_NONE};

    for (int i = 0; i < 3; i++) {
        bool pressed = (digitalRead(_pins[i]) == LOW);

        if (pressed && !_wasPressed[i]) {
            _pressStart[i] = millis();
            _longTriggered[i] = false;
        }

        if (pressed && _wasPressed[i] && !_longTriggered[i]) {
            if (millis() - _pressStart[i] > 2000) {
                _longTriggered[i] = true;
                _pending = {(ButtonKey)i, BTN_LONG_PRESS};
            }
        }

        if (!pressed && _wasPressed[i]) {
            if (!_longTriggered[i] && millis() - _pressStart[i] > 50) {
                _pending = {(ButtonKey)i, BTN_SHORT_PRESS};
            }
        }

        _wasPressed[i] = pressed;
    }
}

ButtonState Button::getState() {
    return _pending;
}

bool Button::isAnyPressed() {
    for (int i = 0; i < 3; i++) {
        if (digitalRead(_pins[i]) == LOW) return true;
    }
    return false;
}