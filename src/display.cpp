#include "display.h"
#include <SPI.h>
#include <Fonts/FreeSansBold18pt7b.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeMonoBold12pt7b.h>
#include <Fonts/FreeMonoBold9pt7b.h>

static SPIClass hspi(HSPI);

Display::Display() : _display(nullptr), _canvas(nullptr), _mode(MODE_STANDBY) {}

bool Display::begin() {
    // 显式配置墨水屏控制引脚 (arduino-esp32 3.x 要求 pinMode 后才能 digitalWrite,
    // 否则 CS/DC/RST 信号无效导致墨水屏从不刷新, 屏幕停留在出厂画面)
    pinMode(PIN_CS, OUTPUT);
    digitalWrite(PIN_CS, HIGH);
    pinMode(PIN_DC, OUTPUT);
    pinMode(PIN_RST, OUTPUT);
    pinMode(PIN_BUSY, INPUT);

    _display = new DisplayDriver(GxEPD2_750_GDEY075T7(PIN_CS, PIN_DC, PIN_RST, PIN_BUSY));
    _canvas = new GFXcanvas1(SCREEN_W, SCREEN_H);

    hspi.begin(PIN_SCK, -1, PIN_MOSI, -1);
    _display->epd2.selectSPI(hspi, SPISettings(4000000, MSBFIRST, SPI_MODE0));

    // 官方示例参数: 115200 串口诊断, 2ms reset pulse (Waveshare/Seeed "clever" reset 电路)
    _display->init(115200, true, 2, false);
    _display->setRotation(0);
    _display->setTextColor(GxEPD_BLACK);
    _display->setTextWrap(false);

    _canvas->setRotation(0);
    _canvas->setTextColor(1);   // 1 = black in canvas
    _canvas->setTextWrap(false);
    _canvas->fillScreen(0);     // 0 = white

    Serial.println("[Display] Initialized");
    return true;
}

// Blit canvas framebuffer to e-paper and refresh (单次刷新, 不叠加 display())
void Display::_flush() {
    // canvas: 1=black, 0=white. GxEPD2 drawImage invert=true maps 1->black.
    // NOTE: GDEY075T7::drawImage() 内部已调用 refresh() 完成刷新, 不要再调 display()
    _display->drawImage(_canvas->getBuffer(), 0, 0, SCREEN_W, SCREEN_H, true, false, false);
}

void Display::setMode(DisplayMode mode) {
    if (_mode != mode) {
        _mode = mode;
        _canvas->fillScreen(0);
        _flush();
    }
}

DisplayMode Display::getMode() { return _mode; }

void Display::_drawHeader(const String& title) {
    _canvas->fillRect(0, 0, SCREEN_W, 32, 1);
    _canvas->setTextColor(0);
    _canvas->setFont(&FreeSansBold12pt7b);
    _canvas->setCursor(8, 24);
    _canvas->print(title);
}

void Display::_drawFooter(const String& hint) {
    _canvas->setTextColor(1);
    _canvas->setFont(&FreeMonoBold9pt7b);
    int16_t x, y;
    uint16_t w, h;
    _canvas->getTextBounds(hint, 0, 0, &x, &y, &w, &h);
    _canvas->setCursor((SCREEN_W - w) / 2, SCREEN_H - 8);
    _canvas->print(hint);
}

void Display::showStandby(const String& time, const String& date, const String& weather, const String& todo) {
    if (_mode != MODE_STANDBY) {
        _canvas->fillScreen(0);
    }

    _canvas->setTextColor(1);
    _canvas->setFont(&FreeSansBold18pt7b);
    int16_t x, y;
    uint16_t w, h;
    _canvas->getTextBounds(time, 0, 0, &x, &y, &w, &h);
    _canvas->setCursor((SCREEN_W - w) / 2, 80);
    _canvas->print(time);

    // Date
    _canvas->setFont(&FreeSansBold12pt7b);
    _canvas->getTextBounds(date, 0, 0, &x, &y, &w, &h);
    _canvas->setCursor((SCREEN_W - w) / 2, 120);
    _canvas->print(date);

    // Weather
    _canvas->setFont(&FreeSansBold12pt7b);
    _canvas->setCursor(16, 170);
    _canvas->print(weather);

    // Todo
    _canvas->setFont(&FreeMonoBold12pt7b);
    _canvas->setCursor(16, 220);
    _canvas->print(todo);

    _drawFooter("短按:对话 | 长按:阅读");
    _flush();
    _mode = MODE_STANDBY;
}

void Display::showDialog(const String& userMsg, const String& aiMsg) {
    if (_mode != MODE_DIALOG) {
        _canvas->fillScreen(0);
    }

    _drawHeader("小墨");

    _canvas->setFont(&FreeMonoBold12pt7b);
    _canvas->setTextColor(1);
    int16_t x, y;
    uint16_t w, h;
    _canvas->getTextBounds(userMsg, 0, 0, &x, &y, &w, &h);
    _canvas->setCursor(SCREEN_W - w - 8, 60);
    _canvas->print(userMsg);

    _canvas->setFont(&FreeMonoBold9pt7b);
    _canvas->setCursor(8, 100);
    _canvas->print(aiMsg);

    _drawFooter("30s无操作返回待机");
    _flush();
    _mode = MODE_DIALOG;
}

void Display::showReading(const String& content, int page, int total) {
    if (_mode != MODE_READING) {
        _canvas->fillScreen(0);
    }

    _drawHeader("阅读模式");

    _canvas->setTextColor(1);
    _canvas->setFont(&FreeMonoBold9pt7b);
    String pageInfo = String(page) + "/" + String(total);
    _canvas->setCursor(SCREEN_W - 60, 24);
    _canvas->print(pageInfo);

    _canvas->setFont(&FreeMonoBold12pt7b);
    _canvas->setCursor(8, 60);
    _canvas->print(content);

    _drawFooter("左/右翻页 | 长按退出");
    _flush();
    _mode = MODE_READING;
}

void Display::clear() {
    _canvas->fillScreen(0);
    _flush();
}

// 纯色测试: 0=全白, 1=全黑, 2=上半黑下半白 — 验证物理屏幕能否被真正驱动
void Display::testPattern(uint8_t mode) {
    _canvas->fillScreen(0);
    if (mode == 1) {
        _canvas->fillScreen(1);
    } else if (mode == 2) {
        _canvas->fillRect(0, 0, SCREEN_W, SCREEN_H / 2, 1);
    }
    _flush();
    Serial.printf("[Display] testPattern %d flushed\n", mode);
}

// Display a server-rendered frame (48000 bytes, GxEPD2 native: 0x00=black, 0xFF=white)
// fullRefresh=false (默认): drawImage 内部 partial 刷新, 快 (~0.4s), 用于对话/阅读/待机 UI
// fullRefresh=true: writeImage + refresh(false) 全屏刷新, 清残影, 用于壁纸切换等整屏换图
void Display::showFrame(const uint8_t* data, bool fullRefresh) {
    if (fullRefresh) {
        _display->writeImage(data, 0, 0, SCREEN_W, SCREEN_H, false, false, false);
        _display->refresh(false);   // 全屏刷新 (自动 _Init_Full + _Update_Full, 清残影)
    } else {
        _display->drawImage(data, 0, 0, SCREEN_W, SCREEN_H, false, false, false);
    }
    // Mirror into canvas (canvas: 1=black, opposite polarity) so dumpFramebuffer works
    uint8_t* cb = _canvas->getBuffer();
    for (uint32_t i = 0; i < 48000; i++) {
        cb[i] = ~data[i];
    }
    _mode = MODE_STANDBY;
}

// 局部刷新指定区域 (时钟用): data 为区域位图 (GxEPD2 native, w*h/8 bytes),
// 坐标 (x,y) 为整屏坐标. 首次上电后必须有过整屏刷新才能局部刷 (库内自动兜底全刷).
void Display::showClockRegion(const uint8_t* data, int x, int y, int w, int h) {
    // GxEPD2_BW::writeImage(bitmap, x, y, w, h, invert, mirror_y, pgm)
    _display->writeImage(data, x, y, w, h, false, false, false);
    // 局部刷新 (GDEY075T7::refresh(x,y,w,h) 内部 _Init_Part + _Update_Part)
    _display->refresh(x, y, w, h);
    // 同步 canvas (区域逐像素取反, 保持 dumpFramebuffer 一致)
    uint8_t* cb = _canvas->getBuffer();
    for (int row = y; row < y + h; row++) {
        for (int col = x; col < x + w; col++) {
            uint32_t bit = row * SCREEN_W + col;
            uint32_t byte = bit >> 3;
            uint8_t mask = 0x80 >> (bit & 7);
            uint32_t rbit = (row - y) * w + (col - x);
            uint32_t rbyte = rbit >> 3;
            uint8_t rmask = 0x80 >> (rbit & 7);
            bool px = (data[rbyte] & rmask) != 0;   // data: 0=black
            if (px) {
                cb[byte] &= ~mask;                  // canvas: 1=black → 清 0
            } else {
                cb[byte] |= mask;                   // 白 → 置 1
            }
        }
    }
    Serial.printf("[Display] clock region refreshed %dx%d @%d,%d\n", w, h, x, y);
}

// Dump current framebuffer as PBM P4 over Serial (for remote screen preview)
void Display::dumpFramebuffer() {
    const uint32_t bufSize = SCREEN_W * SCREEN_H / 8;  // 48000 bytes
    Serial.write('P');
    Serial.write('4');
    Serial.write('\n');
    Serial.print(SCREEN_W);
    Serial.write(' ');
    Serial.print(SCREEN_H);
    Serial.write('\n');
    // canvas: 1=black. PBM P4: 1=black. Direct match, no invert needed.
    const uint8_t* buf = _canvas->getBuffer();
    for (uint32_t i = 0; i < bufSize; i++) {
        Serial.write(buf[i]);
    }
    Serial.println();
    Serial.println("//END");
}