#pragma once
#include <GxEPD2_BW.h>
#include <gdey/GxEPD2_750_GDEY075T7.h>
#include <Adafruit_GFX.h>

// reTerminal E1001 e-paper pins
#define PIN_SCK   7
#define PIN_MOSI  9
#define PIN_CS    10
#define PIN_DC    11
#define PIN_RST   12
#define PIN_BUSY  13

// Screen dimensions
#define SCREEN_W  800
#define SCREEN_H  480

typedef GxEPD2_BW<GxEPD2_750_GDEY075T7, GxEPD2_750_GDEY075T7::HEIGHT> DisplayDriver;

enum DisplayMode {
    MODE_STANDBY,
    MODE_DIALOG,
    MODE_READING
};

class Display {
public:
    Display();
    bool begin();
    void showStandby(const String& time, const String& date, const String& weather, const String& todo);
    void showDialog(const String& userMsg, const String& aiMsg);
    void showReading(const String& content, int page, int total);
    void clear();
    void setMode(DisplayMode mode);
    DisplayMode getMode();
    void showFrame(const uint8_t* data, bool fullRefresh = false);
    void showClockRegion(const uint8_t* data, int x, int y, int w, int h);
    void dumpFramebuffer();
    void testPattern(uint8_t mode);

private:
    DisplayDriver* _display;
    GFXcanvas1* _canvas;   // own framebuffer (public getBuffer)
    DisplayMode _mode;
    void _drawHeader(const String& title);
    void _drawFooter(const String& hint);
    void _flush();
};