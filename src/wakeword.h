#pragma once

#include <Arduino.h>

// 唤醒检测标志，由 ESP_SR 回调置位，main loop 消费。
extern volatile bool wakewordDetected;

bool wakewordBegin();
void wakewordEnd();
bool wakewordIsRunning();
