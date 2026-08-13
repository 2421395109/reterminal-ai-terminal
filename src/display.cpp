#include "display.h"
#include <SPI.h>
#include <Fonts/FreeSansBold18pt7b.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeMonoBold12pt7b.h>
#include <Fonts/FreeMonoBold9pt7b.h>

static SPIClass hspi(HSPI);

Display::Display() : _display(nullptr), _mode(MODE_STANDBY) {}

bool Display::begin() {
    _display = new DisplayDriver(GxEPD2_750_GDEY075T7(PIN_CS, PIN_DC, PIN_RST, PIN_BUSY));

    hspi.begin(PIN_SCK, -1, PIN_MOSI, -1);
    _display->epd2.selectSPI(hspi, SPISettings(2000000, MSBFIRST, SPI_MODE0));

    _display->init(0, true, 50, false);
    _display->setRotation(0);
    _display->setTextColor(GxEPD_BLACK);
    _display->setTextWrap(false);

    Serial.println("[Display] Initialized");
    return true;
}

void Display::setMode(DisplayMode mode) {
    if (_mode != mode) {
        _mode = mode;
        _display->fillScreen(GxEPD_WHITE);
        _display->display(false);
    }
}

DisplayMode Display::getMode() { return _mode; }

void Display::_drawHeader(const String& title) {
    _display->fillRect(0, 0, SCREEN_W, 32, GxEPD_BLACK);
    _display->setTextColor(GxEPD_WHITE);
    _display->setFont(&FreeSansBold12pt7b);
    _display->setCursor(8, 24);
    _display->print(title);
}

void Display::_drawFooter(const String& hint) {
    _display->setTextColor(GxEPD_BLACK);
    _display->setFont(&FreeMonoBold9pt7b);
    int16_t x, y;
    uint16_t w, h;
    _display->getTextBounds(hint, 0, 0, &x, &y, &w, &h);
    _display->setCursor((SCREEN_W - w) / 2, SCREEN_H - 8);
    _display->print(hint);
}

void Display::showStandby(const String& time, const String& date, const String& weather, const String& todo) {
    if (_mode != MODE_STANDBY) {
        _display->fillScreen(GxEPD_WHITE);
    }

    _display->setTextColor(GxEPD_BLACK);
    _display->setFont(&FreeSansBold18pt7b);
    int16_t x, y;
    uint16_t w, h;
    _display->getTextBounds(time, 0, 0, &x, &y, &w, &h);
    _display->setCursor((SCREEN_W - w) / 2, 80);
    _display->print(time);

    // Date
    _display->setFont(&FreeSansBold12pt7b);
    _display->getTextBounds(date, 0, 0, &x, &y, &w, &h);
    _display->setCursor((SCREEN_W - w) / 2, 120);
    _display->print(date);

    // Weather
    _display->setFont(&FreeSansBold12pt7b);
    _display->setCursor(16, 170);
    _display->print(weather);

    // Todo
    _display->setFont(&FreeMonoBold12pt7b);
    _display->setCursor(16, 220);
    _display->print(todo);

    _drawFooter("短按:对话 | 长按:阅读");
    _display->display(false);
    _mode = MODE_STANDBY;
}

void Display::showDialog(const String& userMsg, const String& aiMsg) {
    if (_mode != MODE_DIALOG) {
        _display->fillScreen(GxEPD_WHITE);
    }

    _drawHeader("小墨");

    _display->setFont(&FreeMonoBold12pt7b);
    _display->setTextColor(GxEPD_BLACK);
    int16_t x, y;
    uint16_t w, h;
    _display->getTextBounds(userMsg, 0, 0, &x, &y, &w, &h);
    _display->setCursor(SCREEN_W - w - 8, 60);
    _display->print(userMsg);

    _display->setFont(&FreeMonoBold9pt7b);
    _display->setCursor(8, 100);
    _display->print(aiMsg);

    _drawFooter("30s无操作返回待机");
    _display->display(true);
    _mode = MODE_DIALOG;
}

void Display::showReading(const String& content, int page, int total) {
    if (_mode != MODE_READING) {
        _display->fillScreen(GxEPD_WHITE);
    }

    _drawHeader("阅读模式");

    _display->setTextColor(GxEPD_BLACK);
    _display->setFont(&FreeMonoBold9pt7b);
    String pageInfo = String(page) + "/" + String(total);
    _display->setCursor(SCREEN_W - 60, 24);
    _display->print(pageInfo);

    _display->setFont(&FreeMonoBold12pt7b);
    _display->setCursor(8, 60);
    _display->print(content);

    _drawFooter("左/右翻页 | 长按退出");
    _display->display(false);
    _mode = MODE_READING;
}

void Display::clear() {
    _display->fillScreen(GxEPD_WHITE);
    _display->display(false);
}