#include "protocol.h"

static constexpr unsigned long RX_INTERBYTE_TIMEOUT_MS = 1500;

SerialProtocol::SerialProtocol() {}

bool SerialProtocol::begin(uint8_t* rxPayloadBuf, uint32_t rxBufCap) {
    _rxBuf = rxPayloadBuf;
    _rxCap = rxBufCap;
    _reset();
    return _rxBuf != nullptr && _rxCap >= PROTO_MAX_PAYLOAD;
}

void SerialProtocol::_reset() {
    _state = WAIT_MAGIC_0;
    _headerIdx = 0;
    _crcIdx = 0;
    _payloadLen = 0;
    _payloadIdx = 0;
}

uint32_t SerialProtocol::crc32Update(uint32_t crc, const uint8_t* data, size_t len) {
    crc = ~crc;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320UL : (crc >> 1);
        }
    }
    return ~crc;
}

uint32_t SerialProtocol::crc32(const uint8_t* data, size_t len) {
    return crc32Update(0, data, len);
}

bool SerialProtocol::poll(Packet& outPacket) {
    unsigned long now = millis();
    if (_state != WAIT_MAGIC_0 && (now - _lastByteMs) > RX_INTERBYTE_TIMEOUT_MS) {
        _reset();
    }

    while (Serial.available() > 0) {
        int r = Serial.read();
        if (r < 0) break;
        uint8_t b = (uint8_t)r;
        _lastByteMs = now;

        switch (_state) {
            case WAIT_MAGIC_0:
                if (b == PROTO_MAGIC_0) _state = WAIT_MAGIC_1;
                break;

            case WAIT_MAGIC_1:
                if (b == PROTO_MAGIC_1) {
                    _headerIdx = 0;
                    _state = READ_HEADER;
                } else if (b != PROTO_MAGIC_0) {
                    _state = WAIT_MAGIC_0;
                }
                break;

            case READ_HEADER:
                _header[_headerIdx++] = b;
                if (_headerIdx == 7) {
                    uint8_t ver = _header[0];
                    uint8_t cmd = _header[1];
                    uint8_t seq = _header[2];
                    _payloadLen = (uint32_t)_header[3]
                                | ((uint32_t)_header[4] << 8)
                                | ((uint32_t)_header[5] << 16)
                                | ((uint32_t)_header[6] << 24);

                    if (ver != PROTO_VERSION || _payloadLen > _rxCap) {
                        sendAck(cmd, seq, ACK_ERR_LEN);
                        _reset();
                        break;
                    }
                    _payloadIdx = 0;
                    _crcIdx = 0;
                    _state = (_payloadLen > 0) ? READ_PAYLOAD : READ_CRC;
                }
                break;

            case READ_PAYLOAD:
                _rxBuf[_payloadIdx++] = b;
                // Bulk-read available payload bytes for speed at 921600 baud
                while (_payloadIdx < _payloadLen && Serial.available() > 0) {
                    size_t avail = (size_t)Serial.available();
                    size_t rem = _payloadLen - _payloadIdx;
                    size_t toRead = avail < rem ? avail : rem;
                    size_t got = Serial.readBytes(_rxBuf + _payloadIdx, toRead);
                    _payloadIdx += got;
                    if (got == 0) break;
                }
                if (_payloadIdx == _payloadLen) {
                    _crcIdx = 0;
                    _state = READ_CRC;
                }
                break;

            case READ_CRC:
                _crcBytes[_crcIdx++] = b;
                if (_crcIdx == 4) {
                    uint32_t expectedCrc = (uint32_t)_crcBytes[0]
                                         | ((uint32_t)_crcBytes[1] << 8)
                                         | ((uint32_t)_crcBytes[2] << 16)
                                         | ((uint32_t)_crcBytes[3] << 24);

                    uint8_t magic[2] = {PROTO_MAGIC_0, PROTO_MAGIC_1};
                    uint32_t calc = crc32Update(0, magic, 2);
                    calc = crc32Update(calc, _header, 7);
                    if (_payloadLen > 0) {
                        calc = crc32Update(calc, _rxBuf, _payloadLen);
                    }

                    uint8_t cmd = _header[1];
                    uint8_t seq = _header[2];
                    uint32_t len = _payloadLen;
                    _reset();

                    if (calc != expectedCrc) {
                        sendAck(cmd, seq, ACK_ERR_CRC);
                        break;
                    }

                    outPacket.cmd = cmd;
                    outPacket.seq = seq;
                    outPacket.len = len;
                    outPacket.payload = _rxBuf;
                    return true;
                }
                break;
        }
    }
    return false;
}

void SerialProtocol::_sendFrame(uint8_t cmd, uint8_t seq, const uint8_t* payload, uint32_t len) {
    uint8_t hdr[9];
    hdr[0] = PROTO_MAGIC_0;
    hdr[1] = PROTO_MAGIC_1;
    hdr[2] = PROTO_VERSION;
    hdr[3] = cmd;
    hdr[4] = seq;
    hdr[5] = (uint8_t)(len & 0xFF);
    hdr[6] = (uint8_t)((len >> 8) & 0xFF);
    hdr[7] = (uint8_t)((len >> 16) & 0xFF);
    hdr[8] = (uint8_t)((len >> 24) & 0xFF);

    uint32_t crc = crc32Update(0, hdr, 9);
    if (len > 0 && payload) {
        crc = crc32Update(crc, payload, len);
    }

    uint8_t crcBuf[4] = {
        (uint8_t)(crc & 0xFF),
        (uint8_t)((crc >> 8) & 0xFF),
        (uint8_t)((crc >> 16) & 0xFF),
        (uint8_t)((crc >> 24) & 0xFF)
    };

    Serial.write(hdr, 9);
    if (len > 0 && payload) {
        Serial.write(payload, len);
    }
    Serial.write(crcBuf, 4);
}

void SerialProtocol::sendAck(uint8_t ackCmd, uint8_t ackSeq, uint8_t status) {
    uint8_t p[3] = {ackCmd, ackSeq, status};
    _sendFrame(EVT_ACK, _txSeq++, p, sizeof(p));
}

void SerialProtocol::sendTelemetry(int16_t tempX100, uint16_t humX100,
                                   uint8_t battPct, uint16_t battMv, uint32_t uptimeSec) {
    uint8_t p[11];
    p[0]  = (uint8_t)(tempX100 & 0xFF);
    p[1]  = (uint8_t)((tempX100 >> 8) & 0xFF);
    p[2]  = (uint8_t)(humX100 & 0xFF);
    p[3]  = (uint8_t)((humX100 >> 8) & 0xFF);
    p[4]  = battPct;
    p[5]  = (uint8_t)(battMv & 0xFF);
    p[6]  = (uint8_t)((battMv >> 8) & 0xFF);
    p[7]  = (uint8_t)(uptimeSec & 0xFF);
    p[8]  = (uint8_t)((uptimeSec >> 8) & 0xFF);
    p[9]  = (uint8_t)((uptimeSec >> 16) & 0xFF);
    p[10] = (uint8_t)((uptimeSec >> 24) & 0xFF);
    _sendFrame(EVT_TELEMETRY, _txSeq++, p, sizeof(p));
}

void SerialProtocol::sendButton(uint8_t key, uint8_t event) {
    uint8_t p[2] = {key, event};
    _sendFrame(EVT_BUTTON, _txSeq++, p, sizeof(p));
}

bool SerialProtocol::decodeBitmap(uint8_t encoding, const uint8_t* src, size_t srcLen,
                                  uint8_t* dst, size_t expectedBytes) {
    if (!src || !dst) return false;

    if (encoding == ENC_RAW) {
        if (srcLen != expectedBytes) return false;
        memcpy(dst, src, expectedBytes);
        return true;
    }

    if (encoding == ENC_PACKBITS_RLE) {
        size_t inPos = 0;
        size_t outPos = 0;
        while (inPos < srcLen && outPos < expectedBytes) {
            int8_t ctrl = (int8_t)src[inPos++];
            if (ctrl >= 0) {
                size_t count = (size_t)ctrl + 1;
                if (inPos + count > srcLen || outPos + count > expectedBytes) {
                    return false;
                }
                memcpy(dst + outPos, src + inPos, count);
                inPos += count;
                outPos += count;
            } else if (ctrl != -128) {
                size_t count = (size_t)(-ctrl) + 1;
                if (inPos >= srcLen || outPos + count > expectedBytes) {
                    return false;
                }
                uint8_t val = src[inPos++];
                memset(dst + outPos, val, count);
                outPos += count;
            }
        }
        return outPos == expectedBytes;
    }

    return false;
}
