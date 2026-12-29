use crc32fast::Hasher;

pub const PROTO_MAGIC_0: u8 = 0x45; // 'E'
pub const PROTO_MAGIC_1: u8 = 0x4B; // 'K'
pub const PROTO_VERSION: u8 = 0x02;
pub const PROTO_MAX_PAYLOAD: usize = 49152;
pub const FRAME_BYTES: usize = 48000;

pub const CMD_PING: u8 = 0x01;
pub const CMD_FRAME_FULL: u8 = 0x02;
pub const CMD_FRAME_PARTIAL: u8 = 0x03;
pub const CMD_REGION_PARTIAL: u8 = 0x04;
pub const CMD_CACHE_SLEEP_WP: u8 = 0x05;
pub const CMD_ENTER_SLEEP: u8 = 0x06;
pub const CMD_GET_TELEMETRY: u8 = 0x07;

pub const EVT_ACK: u8 = 0x80;
pub const EVT_TELEMETRY: u8 = 0x81;
pub const EVT_BUTTON: u8 = 0x82;

pub const ENC_RAW: u8 = 0x00;
pub const ENC_PACKBITS_RLE: u8 = 0x01;

/// PackBits RLE encoder matching firmware/src/protocol.cpp
pub fn encode_packbits_rle(src: &[u8]) -> Vec<u8> {
    let mut out = Vec::with_capacity(src.len() / 2);
    let mut i = 0;
    let n = src.len();

    while i < n {
        // Check for a run of >= 3 identical bytes
        let mut run = 1;
        while i + run < n && run < 128 && src[i + run] == src[i] {
            run += 1;
        }
        if run >= 3 {
            let ctrl = (1 - (run as i32)) as i8; // run in 3..=128 -> ctrl in -2..=-127
            out.push(ctrl as u8);
            out.push(src[i]);
            i += run;
        } else {
            // Literal run until a 3+ repeat or max 128 bytes
            let start = i;
            let mut lit = 0;
            while i < n && lit < 128 {
                if i + 2 < n && src[i] == src[i + 1] && src[i] == src[i + 2] {
                    break;
                }
                i += 1;
                lit += 1;
            }
            if lit > 0 {
                out.push((lit - 1) as u8);
                out.extend_from_slice(&src[start..start + lit]);
            }
        }
    }
    out
}

/// Choose optimal encoding (RLE if smaller, else RAW) and prepend 1-byte encoding tag
pub fn pack_bitmap_payload(raw: &[u8]) -> Vec<u8> {
    let rle = encode_packbits_rle(raw);
    if rle.len() < raw.len() {
        let mut out = Vec::with_capacity(1 + rle.len());
        out.push(ENC_PACKBITS_RLE);
        out.extend_from_slice(&rle);
        out
    } else {
        let mut out = Vec::with_capacity(1 + raw.len());
        out.push(ENC_RAW);
        out.extend_from_slice(raw);
        out
    }
}

pub fn build_frame(cmd: u8, seq: u8, payload: &[u8]) -> Vec<u8> {
    let len = payload.len() as u32;
    let mut frame = Vec::with_capacity(9 + payload.len() + 4);
    frame.push(PROTO_MAGIC_0);
    frame.push(PROTO_MAGIC_1);
    frame.push(PROTO_VERSION);
    frame.push(cmd);
    frame.push(seq);
    frame.extend_from_slice(&len.to_le_bytes());
    frame.extend_from_slice(payload);

    let mut hasher = Hasher::new();
    hasher.update(&frame);
    let crc = hasher.finalize();
    frame.extend_from_slice(&crc.to_le_bytes());
    frame
}

#[derive(Debug, Clone)]
pub enum DeviceEvent {
    Ack { ack_cmd: u8, ack_seq: u8, status: u8 },
    Telemetry {
        temp_c: Option<f32>,
        hum_rh: Option<f32>,
        batt_pct: u8,
        batt_mv: u16,
        uptime_s: u32,
    },
    Button { key: u8, event: u8 },
}

pub struct FrameParser {
    buf: Vec<u8>,
}

impl FrameParser {
    pub fn new() -> Self {
        Self { buf: Vec::with_capacity(256) }
    }

    pub fn push(&mut self, bytes: &[u8]) -> Vec<DeviceEvent> {
        self.buf.extend_from_slice(bytes);
        let mut events = Vec::new();

        loop {
            // Find magic header
            let Some(pos) = self.buf.windows(2).position(|w| w[0] == PROTO_MAGIC_0 && w[1] == PROTO_MAGIC_1) else {
                if self.buf.last() == Some(&PROTO_MAGIC_0) {
                    let keep = *self.buf.last().unwrap();
                    self.buf.clear();
                    self.buf.push(keep);
                } else {
                    self.buf.clear();
                }
                break;
            };
            if pos > 0 {
                self.buf.drain(0..pos);
            }
            if self.buf.len() < 13 {
                break;
            }
            let ver = self.buf[2];
            let cmd = self.buf[3];
            let len = u32::from_le_bytes([self.buf[5], self.buf[6], self.buf[7], self.buf[8]]) as usize;
            if ver != PROTO_VERSION || len > PROTO_MAX_PAYLOAD {
                self.buf.drain(0..2);
                continue;
            }
            let total = 9 + len + 4;
            if self.buf.len() < total {
                break;
            }

            let expected_crc = u32::from_le_bytes([
                self.buf[9 + len],
                self.buf[9 + len + 1],
                self.buf[9 + len + 2],
                self.buf[9 + len + 3],
            ]);
            let mut hasher = Hasher::new();
            hasher.update(&self.buf[..9 + len]);
            let calc_crc = hasher.finalize();

            let payload = self.buf[9..9 + len].to_vec();
            self.buf.drain(0..total);

            if calc_crc != expected_crc {
                continue;
            }

            match cmd {
                EVT_ACK if payload.len() >= 3 => {
                    events.push(DeviceEvent::Ack {
                        ack_cmd: payload[0],
                        ack_seq: payload[1],
                        status: payload[2],
                    });
                }
                EVT_TELEMETRY if payload.len() >= 11 => {
                    let t100 = i16::from_le_bytes([payload[0], payload[1]]);
                    let h100 = u16::from_le_bytes([payload[2], payload[3]]);
                    let batt_pct = payload[4];
                    let batt_mv = u16::from_le_bytes([payload[5], payload[6]]);
                    let uptime_s = u32::from_le_bytes([payload[7], payload[8], payload[9], payload[10]]);
                    events.push(DeviceEvent::Telemetry {
                        temp_c: if t100 == i16::MIN { None } else { Some(t100 as f32 / 100.0) },
                        hum_rh: if h100 == 0xFFFF { None } else { Some(h100 as f32 / 100.0) },
                        batt_pct,
                        batt_mv,
                        uptime_s,
                    });
                }
                EVT_BUTTON if payload.len() >= 2 => {
                    events.push(DeviceEvent::Button {
                        key: payload[0],
                        event: payload[1],
                    });
                }
                _ => {}
            }
        }
        events
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn packbits_roundtrip_sparse_and_dense() {
        let mut sparse = vec![0xFFu8; FRAME_BYTES];
        for i in 1000..1500 {
            sparse[i] = (i as u8).wrapping_mul(37);
        }
        for i in 20000..21000 {
            sparse[i] = 0x00;
        }
        let encoded = encode_packbits_rle(&sparse);
        assert!(encoded.len() < FRAME_BYTES / 5, "sparse e-ink frame should compress >80%");

        let mut decoded = Vec::with_capacity(FRAME_BYTES);
        let mut idx = 0;
        while idx < encoded.len() {
            let ctrl = encoded[idx] as i8;
            idx += 1;
            if ctrl >= 0 {
                let count = (ctrl as usize) + 1;
                decoded.extend_from_slice(&encoded[idx..idx + count]);
                idx += count;
            } else if ctrl != -128 {
                let count = ((-ctrl) as usize) + 1;
                let val = encoded[idx];
                idx += 1;
                decoded.resize(decoded.len() + count, val);
            }
        }
        assert_eq!(decoded, sparse);
    }

    #[test]
    fn frame_parser_handles_noise_and_fragmentation() {
        let payload = [0x64, 0x09, 0xE8, 0x13, 85, 0xB8, 0x0F, 120, 0, 0, 0];
        let frame = build_frame(EVT_TELEMETRY, 7, &payload);
        let mut parser = FrameParser::new();

        let mut stream = vec![0x00, 0x45, 0x99, 0xAA];
        stream.extend_from_slice(&frame);

        let mut events = Vec::new();
        for chunk in stream.chunks(5) {
            events.extend(parser.push(chunk));
        }
        assert_eq!(events.len(), 1);
        match &events[0] {
            DeviceEvent::Telemetry { temp_c, hum_rh, batt_pct, batt_mv, uptime_s } => {
                assert!((temp_c.unwrap() - 24.04).abs() < 0.01);
                assert!((hum_rh.unwrap() - 50.96).abs() < 0.01);
                assert_eq!(*batt_pct, 85);
                assert_eq!(*batt_mv, 4024);
                assert_eq!(*uptime_s, 120);
            }
            other => panic!("unexpected event: {:?}", other),
        }
    }
}
