#pragma once
#include <Arduino.h>
#include <GxEPD2_BW.h>
#include <gdey/GxEPD2_750_GDEY075T7.h>

// Seeed reTerminal E1001 7.5" 800x480 e-paper pins (verified from v1)
constexpr int EPD_PIN_SCK  = 7;
constexpr int EPD_PIN_MOSI = 9;
constexpr int EPD_PIN_CS   = 10;
constexpr int EPD_PIN_DC   = 11;
constexpr int EPD_PIN_RST  = 12;
constexpr int EPD_PIN_BUSY = 13;

constexpr int SCREEN_W = 800;
constexpr int SCREEN_H = 480;

typedef GxEPD2_BW<GxEPD2_750_GDEY075T7, GxEPD2_750_GDEY075T7::HEIGHT> DisplayDriver;

class Display {
public:
    Display();
    // initial=true on cold power-on; initial=false when waking from Deep Sleep to preserve image
    bool begin(bool initial = true);

    // GxEPD2 native 1-bit bitmap (0=black, 1=white), 48000 bytes
    void showFull(const uint8_t* bitmap);
    void showPartial(const uint8_t* bitmap);

    // Partial region update (x and w must be multiples of 8)
    void showRegion(const uint8_t* bitmap, int16_t x, int16_t y, int16_t w, int16_t h);

    // Minimal geometric waiting screen on cold boot before USB host connects
    void showWaitingScreen();

    // Put e-paper controller into zero-power hibernate state before Deep Sleep
    void hibernate();

private:
    DisplayDriver* _epd = nullptr;
    bool _initialized = false;
};
