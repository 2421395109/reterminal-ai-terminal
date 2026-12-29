#include <Arduino.h>
#include <LittleFS.h>
#include <esp_sleep.h>
#include "protocol.h"
#include "display.h"
#include "sensor.h"
#include "button.h"

// Buzzer silenced permanently for quiet office desk operation
static constexpr int PIN_BUZZER = 45;

// Sleep wallpaper cached in LittleFS (48000 bytes, GxEPD2 native 1-bit)
static constexpr const char* SLEEP_WP_PATH = "/sleep.bin";

// Timeouts
static constexpr unsigned long HOST_HEARTBEAT_TIMEOUT_MS = 90000;  // 90s after host seen -> Deep Sleep
static constexpr unsigned long COLD_BOOT_IDLE_TIMEOUT_MS = 120000; // 120s without host -> Deep Sleep
static constexpr unsigned long TELEMETRY_INTERVAL_MS     = 30000;  // 30s sensor report while connected

static SerialProtocol proto;
static Display        display;
static Sensors        sensors;
static Buttons        buttons;

static uint8_t* rxBuf    = nullptr;
static uint8_t* frameBuf = nullptr;

static bool          hostSeen        = false;
static unsigned long lastHostRxMs    = 0;
static unsigned long lastTelemetryMs = 0;
static unsigned long bootMs          = 0;

static void pushTelemetryNow() {
    TelemetrySample s = sensors.readAll();
    int16_t  t100 = s.sensorOk ? (int16_t)lroundf(s.tempC * 100.0f) : INT16_MIN;
    uint16_t h100 = s.sensorOk ? (uint16_t)lroundf(s.humRH * 100.0f) : 0xFFFF;
    proto.sendTelemetry(t100, h100, s.battPct, s.battMv, (uint32_t)(millis() / 1000UL));
    lastTelemetryMs = millis();
}

static bool saveSleepWallpaper(const uint8_t* bitmap) {
    File f = LittleFS.open(SLEEP_WP_PATH, FILE_WRITE);
    if (!f) return false;
    size_t written = f.write(bitmap, FRAME_BYTES);
    f.close();
    return written == FRAME_BYTES;
}

static bool renderCachedSleepWallpaper() {
    if (!frameBuf || !LittleFS.exists(SLEEP_WP_PATH)) return false;
    File f = LittleFS.open(SLEEP_WP_PATH, FILE_READ);
    if (!f || f.size() != FRAME_BYTES) {
        if (f) f.close();
        return false;
    }
    size_t readLen = f.read(frameBuf, FRAME_BYTES);
    f.close();
    if (readLen != FRAME_BYTES) return false;

    display.showFull(frameBuf);
    return true;
}

static void enterDeepSleep(bool showCachedWallpaper) {
    if (showCachedWallpaper) {
        renderCachedSleepWallpaper();
    }
    display.hibernate();

    // Ensure battery sampling circuit stays off
    digitalWrite(BATTERY_ENABLE_PIN, LOW);
    digitalWrite(PIN_BUZZER, LOW);

    // Wait briefly if a button is currently held down so we don't wake immediately
    unsigned long waitStart = millis();
    while (buttons.isAnyPressed() && (millis() - waitStart < 3000)) {
        delay(20);
    }

    // Wake on any of the 3 physical RTC buttons (GPIO3/4/5 active-low)
    const uint64_t wakeMask = (1ULL << PIN_BTN_SELECT)
                            | (1ULL << PIN_BTN_RIGHT)
                            | (1ULL << PIN_BTN_LEFT);
    esp_sleep_enable_ext1_wakeup(wakeMask, ESP_EXT1_WAKEUP_ANY_LOW);

    Serial.flush();
    delay(30);
    esp_deep_sleep_start();
}

static void handlePacket(const Packet& pkt) {
    bool wasHostSeen = hostSeen;
    hostSeen = true;
    lastHostRxMs = millis();

    switch (pkt.cmd) {
        case CMD_PING:
            proto.sendAck(pkt.cmd, pkt.seq, ACK_OK);
            if (!wasHostSeen) {
                pushTelemetryNow();
            }
            break;

        case CMD_GET_TELEMETRY:
            proto.sendAck(pkt.cmd, pkt.seq, ACK_OK);
            pushTelemetryNow();
            break;

        case CMD_FRAME_FULL:
        case CMD_FRAME_PARTIAL: {
            if (pkt.len < 2 || !frameBuf) {
                proto.sendAck(pkt.cmd, pkt.seq, ACK_ERR_LEN);
                break;
            }
            uint8_t enc = pkt.payload[0];
            if (!SerialProtocol::decodeBitmap(enc, pkt.payload + 1, pkt.len - 1, frameBuf, FRAME_BYTES)) {
                proto.sendAck(pkt.cmd, pkt.seq, ACK_ERR_DECODE);
                break;
            }
            if (pkt.cmd == CMD_FRAME_FULL) {
                display.showFull(frameBuf);
            } else {
                display.showPartial(frameBuf);
            }
            proto.sendAck(pkt.cmd, pkt.seq, ACK_OK);
            break;
        }

        case CMD_REGION_PARTIAL: {
            // Header: x(u16), y(u16), w(u16), h(u16), enc(u8), data...
            if (pkt.len < 10 || !frameBuf) {
                proto.sendAck(pkt.cmd, pkt.seq, ACK_ERR_LEN);
                break;
            }
            uint16_t x = (uint16_t)pkt.payload[0] | ((uint16_t)pkt.payload[1] << 8);
            uint16_t y = (uint16_t)pkt.payload[2] | ((uint16_t)pkt.payload[3] << 8);
            uint16_t w = (uint16_t)pkt.payload[4] | ((uint16_t)pkt.payload[5] << 8);
            uint16_t h = (uint16_t)pkt.payload[6] | ((uint16_t)pkt.payload[7] << 8);
            uint8_t enc = pkt.payload[8];

            if ((x & 7) != 0 || (w & 7) != 0 || w == 0 || h == 0 ||
                x + w > SCREEN_W || y + h > SCREEN_H) {
                proto.sendAck(pkt.cmd, pkt.seq, ACK_ERR_LEN);
                break;
            }
            size_t expected = ((size_t)w * (size_t)h) / 8;
            if (expected > FRAME_BYTES ||
                !SerialProtocol::decodeBitmap(enc, pkt.payload + 9, pkt.len - 9, frameBuf, expected)) {
                proto.sendAck(pkt.cmd, pkt.seq, ACK_ERR_DECODE);
                break;
            }
            display.showRegion(frameBuf, (int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h);
            proto.sendAck(pkt.cmd, pkt.seq, ACK_OK);
            break;
        }

        case CMD_CACHE_SLEEP_WP: {
            if (pkt.len < 2 || !frameBuf) {
                proto.sendAck(pkt.cmd, pkt.seq, ACK_ERR_LEN);
                break;
            }
            uint8_t enc = pkt.payload[0];
            if (!SerialProtocol::decodeBitmap(enc, pkt.payload + 1, pkt.len - 1, frameBuf, FRAME_BYTES)) {
                proto.sendAck(pkt.cmd, pkt.seq, ACK_ERR_DECODE);
                break;
            }
            bool saved = saveSleepWallpaper(frameBuf);
            proto.sendAck(pkt.cmd, pkt.seq, saved ? ACK_OK : ACK_ERR_STORAGE);
            break;
        }

        case CMD_ENTER_SLEEP: {
            bool useCached = (pkt.len >= 1) ? (pkt.payload[0] != 0) : true;
            proto.sendAck(pkt.cmd, pkt.seq, ACK_OK);
            Serial.flush();
            enterDeepSleep(useCached);
            break;
        }

        default:
            proto.sendAck(pkt.cmd, pkt.seq, ACK_ERR_CMD);
            break;
    }
}

void setup() {
    // Silence onboard buzzer immediately
    pinMode(PIN_BUZZER, OUTPUT);
    digitalWrite(PIN_BUZZER, LOW);

    // Large RX ring buffer prevents dropped bytes at 921600 baud
    Serial.setRxBufferSize(16384);
    Serial.begin(921600);

    bootMs = millis();
    lastHostRxMs = bootMs;

    // Allocate buffers in PSRAM (8MB available on E1001), fallback to heap
    rxBuf    = (uint8_t*)ps_malloc(PROTO_MAX_PAYLOAD);
    frameBuf = (uint8_t*)ps_malloc(FRAME_BYTES);
    if (!rxBuf)    rxBuf    = (uint8_t*)malloc(PROTO_MAX_PAYLOAD);
    if (!frameBuf) frameBuf = (uint8_t*)malloc(FRAME_BYTES);

    LittleFS.begin(true);
    proto.begin(rxBuf, PROTO_MAX_PAYLOAD);
    buttons.begin();
    sensors.begin();

    esp_sleep_wakeup_cause_t wakeCause = esp_sleep_get_wakeup_cause();
    bool coldBoot = (wakeCause != ESP_SLEEP_WAKEUP_EXT1);
    display.begin(coldBoot);

    // Only paint waiting screen on cold power-on; keep existing image on wake
    if (coldBoot) {
        display.showWaitingScreen();
    }
}

void loop() {
    Packet pkt{};
    if (proto.poll(pkt)) {
        handlePacket(pkt);
    }

    ButtonAction act = buttons.poll();
    if (act.event != BTN_NONE) {
        proto.sendButton(act.key, act.event);
    }

    unsigned long now = millis();

    if (hostSeen) {
        if (now - lastTelemetryMs >= TELEMETRY_INTERVAL_MS) {
            pushTelemetryNow();
        }
        if (now - lastHostRxMs >= HOST_HEARTBEAT_TIMEOUT_MS) {
            // Host disappeared (USB unplugged or Mac slept abruptly) -> static wallpaper + Deep Sleep
            enterDeepSleep(true);
        }
    } else {
        if (now - bootMs >= COLD_BOOT_IDLE_TIMEOUT_MS) {
            // Powered on without USB host (e.g. battery button bump) -> conserve battery immediately
            enterDeepSleep(true);
        }
    }

    delay(2);
}
