#pragma once
#include <Arduino.h>

// EINK v2 binary serial protocol over CH340 UART0 (921600 baud)
// Frame layout:
//   [0..1]   Magic      : 0x45 0x4B ('E', 'K')
//   [2]      Version    : 0x02
//   [3]      Cmd        : uint8
//   [4]      Seq        : uint8
//   [5..8]   Len        : uint32 little-endian (<= 49152)
//   [9..9+L] Payload    : Len bytes
//   [last 4] CRC32      : uint32 little-endian IEEE 802.3 over [0..9+Len-1]

constexpr uint8_t  PROTO_MAGIC_0      = 0x45; // 'E'
constexpr uint8_t  PROTO_MAGIC_1      = 0x4B; // 'K'
constexpr uint8_t  PROTO_VERSION      = 0x02;
constexpr uint32_t PROTO_MAX_PAYLOAD  = 49152;
constexpr uint32_t FRAME_BYTES        = 48000; // 800 * 480 / 8

// Host -> Device commands
constexpr uint8_t CMD_PING            = 0x01;
constexpr uint8_t CMD_FRAME_FULL      = 0x02;
constexpr uint8_t CMD_FRAME_PARTIAL   = 0x03;
constexpr uint8_t CMD_REGION_PARTIAL  = 0x04;
constexpr uint8_t CMD_CACHE_SLEEP_WP  = 0x05;
constexpr uint8_t CMD_ENTER_SLEEP     = 0x06;
constexpr uint8_t CMD_GET_TELEMETRY   = 0x07;

// Device -> Host events
constexpr uint8_t EVT_ACK             = 0x80;
constexpr uint8_t EVT_TELEMETRY       = 0x81;
constexpr uint8_t EVT_BUTTON          = 0x82;

// Frame payload encoding
constexpr uint8_t ENC_RAW             = 0x00;
constexpr uint8_t ENC_PACKBITS_RLE    = 0x01;

// ACK status codes
constexpr uint8_t ACK_OK              = 0x00;
constexpr uint8_t ACK_ERR_CRC         = 0x01;
constexpr uint8_t ACK_ERR_LEN         = 0x02;
constexpr uint8_t ACK_ERR_DECODE      = 0x03;
constexpr uint8_t ACK_ERR_STORAGE     = 0x04;
constexpr uint8_t ACK_ERR_CMD         = 0x05;

struct Packet {
    uint8_t  cmd;
    uint8_t  seq;
    uint32_t len;
    uint8_t* payload;
};

class SerialProtocol {
public:
    SerialProtocol();
    bool begin(uint8_t* rxPayloadBuf, uint32_t rxBufCap);

    // Poll UART0 non-blockingly; returns true when a valid CRC-checked packet is ready.
    bool poll(Packet& outPacket);

    // Send response/event frames to host
    void sendAck(uint8_t ackCmd, uint8_t ackSeq, uint8_t status);
    void sendTelemetry(int16_t tempX100, uint16_t humX100, uint8_t battPct, uint16_t battMv, uint32_t uptimeSec);
    void sendButton(uint8_t key, uint8_t event);

    static uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t len);
    static uint32_t crc32(const uint8_t* data, size_t len);

    // Decode ENC_RAW or ENC_PACKBITS_RLE into dst (exact expectedBytes).
    static bool decodeBitmap(uint8_t encoding, const uint8_t* src, size_t srcLen,
                             uint8_t* dst, size_t expectedBytes);

private:
    enum ParseState {
        WAIT_MAGIC_0,
        WAIT_MAGIC_1,
        READ_HEADER,
        READ_PAYLOAD,
        READ_CRC
    };

    ParseState _state = WAIT_MAGIC_0;
    uint8_t    _header[7] = {}; // ver, cmd, seq, len(4)
    size_t     _headerIdx = 0;
    uint8_t    _crcBytes[4] = {};
    size_t     _crcIdx = 0;
    uint32_t   _payloadLen = 0;
    uint32_t   _payloadIdx = 0;
    uint8_t*   _rxBuf = nullptr;
    uint32_t   _rxCap = 0;
    uint8_t    _txSeq = 0;
    unsigned long _lastByteMs = 0;

    void _reset();
    void _sendFrame(uint8_t cmd, uint8_t seq, const uint8_t* payload, uint32_t len);
};
