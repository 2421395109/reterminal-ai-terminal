#include "button.h"

constexpr int Buttons::PINS[3];
static constexpr unsigned long DEBOUNCE_MS   = 45;
static constexpr unsigned long LONG_PRESS_MS = 1200;

void Buttons::begin() {
    for (int i = 0; i < 3; i++) {
        pinMode(PINS[i], INPUT_PULLUP);
    }
}

ButtonAction Buttons::poll() {
    ButtonAction action{0, BTN_NONE};
    unsigned long now = millis();

    for (int i = 0; i < 3; i++) {
        bool pressed = (digitalRead(PINS[i]) == LOW);

        if (pressed && !_wasPressed[i]) {
            _pressStart[i] = now;
            _longFired[i] = false;
        } else if (pressed && _wasPressed[i] && !_longFired[i]) {
            if (now - _pressStart[i] >= LONG_PRESS_MS) {
                _longFired[i] = true;
                action = {(uint8_t)i, BTN_LONG_PRESS};
            }
        } else if (!pressed && _wasPressed[i]) {
            if (!_longFired[i] && (now - _pressStart[i] >= DEBOUNCE_MS)) {
                action = {(uint8_t)i, BTN_SHORT_PRESS};
            }
        }
        _wasPressed[i] = pressed;
    }
    return action;
}

bool Buttons::isAnyPressed() const {
    for (int i = 0; i < 3; i++) {
        if (digitalRead(PINS[i]) == LOW) return true;
    }
    return false;
}
