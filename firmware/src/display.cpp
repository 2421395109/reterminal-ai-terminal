#include "display.h"
#include <SPI.h>
#include <Fonts/FreeSansBold18pt7b.h>
#include <Fonts/FreeSans12pt7b.h>

static SPIClass hspi(HSPI);

Display::Display() {}

bool Display::begin(bool initial) {
    // Explicit pinMode required on arduino-esp32 3.x before digitalWrite
    pinMode(EPD_PIN_CS, OUTPUT);
    digitalWrite(EPD_PIN_CS, HIGH);
    pinMode(EPD_PIN_DC, OUTPUT);
    pinMode(EPD_PIN_RST, OUTPUT);
    pinMode(EPD_PIN_BUSY, INPUT);

    _epd = new DisplayDriver(GxEPD2_750_GDEY075T7(EPD_PIN_CS, EPD_PIN_DC, EPD_PIN_RST, EPD_PIN_BUSY));
    hspi.begin(EPD_PIN_SCK, -1, EPD_PIN_MOSI, -1);
    _epd->epd2.selectSPI(hspi, SPISettings(4000000, MSBFIRST, SPI_MODE0));

    // serial_diag_bitrate = 0 so GxEPD2 never injects ASCII text into our binary UART0 protocol!
    // 2ms reset pulse required for Seeed/Waveshare clever reset circuit.
    _epd->init(0, initial, 2, false);
    _epd->setRotation(0);
    _initialized = true;
    return true;
}

void Display::showFull(const uint8_t* bitmap) {
    if (!_initialized || !bitmap) return;
    _epd->writeImage(bitmap, 0, 0, SCREEN_W, SCREEN_H, false, false, false);
    _epd->refresh(false); // Full refresh clears ghosting
}

void Display::showPartial(const uint8_t* bitmap) {
    if (!_initialized || !bitmap) return;
    _epd->writeImage(bitmap, 0, 0, SCREEN_W, SCREEN_H, false, false, false);
    _epd->refresh(true);  // Fast partial refresh (~0.4s)
}

void Display::showRegion(const uint8_t* bitmap, int16_t x, int16_t y, int16_t w, int16_t h) {
    if (!_initialized || !bitmap) return;
    if (x < 0 || y < 0 || w <= 0 || h <= 0) return;
    if (x + w > SCREEN_W || y + h > SCREEN_H) return;
    _epd->writeImage(bitmap, x, y, w, h, false, false, false);
    _epd->refresh(x, y, w, h);
}

void Display::showWaitingScreen() {
    if (!_initialized) return;
    _epd->setFullWindow();
    _epd->firstPage();
    do {
        _epd->fillScreen(GxEPD_WHITE);
        _epd->drawRoundRect(40, 40, SCREEN_W - 80, SCREEN_H - 80, 16, GxEPD_BLACK);
        _epd->drawRoundRect(42, 42, SCREEN_W - 84, SCREEN_H - 84, 15, GxEPD_BLACK);

        _epd->setTextColor(GxEPD_BLACK);
        _epd->setFont(&FreeSansBold18pt7b);
        const char* title = "reTerminal Desk v2";
        int16_t x1, y1;
        uint16_t tw, th;
        _epd->getTextBounds(title, 0, 0, &x1, &y1, &tw, &th);
        _epd->setCursor((SCREEN_W - tw) / 2, 215);
        _epd->print(title);

        _epd->drawFastHLine(280, 240, 240, GxEPD_BLACK);

        _epd->setFont(&FreeSans12pt7b);
        const char* sub = "Waiting for USB companion app...";
        _epd->getTextBounds(sub, 0, 0, &x1, &y1, &tw, &th);
        _epd->setCursor((SCREEN_W - tw) / 2, 285);
        _epd->print(sub);
    } while (_epd->nextPage());
}

void Display::hibernate() {
    if (!_initialized) return;
    _epd->hibernate();
}
