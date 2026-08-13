#include <Arduino.h>

void setup() {
    Serial.begin(115200);
    delay(1000);
    Serial.println("reTerminal E1001 booting...");
    Serial.printf("Chip: %s, Flash: %dMB, PSRAM: %dMB\n",
                  ESP.getChipModel(),
                  ESP.getFlashChipSize() / (1024 * 1024),
                  ESP.getPsramSize() / (1024 * 1024));
}

void loop() {
    Serial.println("Alive");
    delay(5000);
}