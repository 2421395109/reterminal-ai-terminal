use crate::protocol::{
    build_frame, pack_bitmap_payload, DeviceEvent, FrameParser, CMD_CACHE_SLEEP_WP,
    CMD_ENTER_SLEEP, CMD_FRAME_FULL, CMD_FRAME_PARTIAL, CMD_GET_TELEMETRY, CMD_PING,
    CMD_REGION_PARTIAL, FRAME_BYTES,
};
use serde::Serialize;
use serialport::{SerialPort, SerialPortType};
use std::io::{Read, Write};
use std::sync::mpsc::{self, Receiver, Sender};
use std::sync::{Arc, Mutex};
use std::thread;
use std::time::{Duration, Instant};
use tauri::{AppHandle, Emitter};

const BAUD_RATE: u32 = 921_600;
const CH340_VID: u16 = 0x1A86;
const CH340_PID: u16 = 0x7523;
const HEARTBEAT_INTERVAL: Duration = Duration::from_secs(20);

#[derive(Debug, Clone, Serialize)]
pub struct PortInfo {
    pub name: String,
    pub label: String,
    pub is_ch340: bool,
}

#[derive(Debug, Clone, Serialize)]
pub struct DeviceStatus {
    pub connected: bool,
    pub port_name: Option<String>,
    pub last_error: Option<String>,
}

#[derive(Debug, Clone, Serialize)]
pub struct TelemetryPayload {
    pub temp_c: Option<f32>,
    pub hum_rh: Option<f32>,
    pub batt_pct: u8,
    pub batt_mv: u16,
    pub uptime_s: u32,
}

#[derive(Debug, Clone, Serialize)]
pub struct ButtonPayload {
    pub key: String,
    pub event: String,
}

pub enum SerialCommand {
    Connect(Option<String>),
    SendFullFrame(Vec<u8>),
    SendPartialFrame(Vec<u8>),
    SendRegion { x: u16, y: u16, w: u16, h: u16, data: Vec<u8> },
    CacheSleepWallpaper(Vec<u8>),
    EnterSleep(bool),
    RequestTelemetry,
}

pub struct SerialManager {
    tx: Sender<SerialCommand>,
    status: Arc<Mutex<DeviceStatus>>,
}

pub fn list_available_ports() -> Vec<PortInfo> {
    let mut out = Vec::new();
    if let Ok(ports) = serialport::available_ports() {
        for p in ports {
            let (is_ch340, label) = match &p.port_type {
                SerialPortType::UsbPort(u) => {
                    let ch = (u.vid == CH340_VID && u.pid == CH340_PID)
                        || p.port_name.to_lowercase().contains("wchusbserial")
                        || p.port_name.to_lowercase().contains("usbserial");
                    let prod = u.product.clone().unwrap_or_else(|| "USB Serial".into());
                    (ch, format!("{} ({})", p.port_name, prod))
                }
                _ => {
                    let ch = p.port_name.to_lowercase().contains("wchusbserial");
                    (ch, p.port_name.clone())
                }
            };
            out.push(PortInfo {
                name: p.port_name,
                label,
                is_ch340,
            });
        }
    }
    // Sort CH340 ports first
    out.sort_by_key(|p| !p.is_ch340);
    out
}

fn find_ch340_port(preferred: &Option<String>) -> Option<String> {
    let ports = list_available_ports();
    if let Some(pref) = preferred {
        if ports.iter().any(|p| &p.name == pref) {
            return Some(pref.clone());
        }
    }
    ports.into_iter().find(|p| p.is_ch340).map(|p| p.name)
}

impl SerialManager {
    pub fn start(app: AppHandle) -> Self {
        let (tx, rx) = mpsc::channel::<SerialCommand>();
        let status = Arc::new(Mutex::new(DeviceStatus {
            connected: false,
            port_name: None,
            last_error: None,
        }));
        let status_bg = Arc::clone(&status);

        thread::spawn(move || {
            run_serial_loop(app, rx, status_bg);
        });

        Self { tx, status }
    }

    pub fn send(&self, cmd: SerialCommand) -> Result<(), String> {
        self.tx.send(cmd).map_err(|e| e.to_string())
    }

    pub fn get_status(&self) -> DeviceStatus {
        self.status.lock().unwrap().clone()
    }
}

fn update_status(app: &AppHandle, shared: &Arc<Mutex<DeviceStatus>>, connected: bool, port_name: Option<String>, last_error: Option<String>) {
    let st = DeviceStatus {
        connected,
        port_name,
        last_error,
    };
    *shared.lock().unwrap() = st.clone();
    let _ = app.emit("device-status", st);
}

fn run_serial_loop(app: AppHandle, rx: Receiver<SerialCommand>, shared_status: Arc<Mutex<DeviceStatus>>) {
    let mut preferred_port: Option<String> = None;
    let mut port: Option<Box<dyn SerialPort>> = None;
    let mut parser = FrameParser::new();
    let mut seq: u8 = 0;
    let mut last_ping = Instant::now() - HEARTBEAT_INTERVAL;
    let mut last_scan = Instant::now() - Duration::from_secs(5);
    let mut read_buf = [0u8; 512];

    loop {
        // 1. Auto-connect if disconnected
        if port.is_none() && last_scan.elapsed() >= Duration::from_secs(2) {
            last_scan = Instant::now();
            if let Some(port_name) = find_ch340_port(&preferred_port) {
                match serialport::new(&port_name, BAUD_RATE)
                    .timeout(Duration::from_millis(30))
                    .open()
                {
                    Ok(mut p) => {
                        let _ = p.write_data_terminal_ready(false);
                        let _ = p.write_request_to_send(false);
                        thread::sleep(Duration::from_millis(120));
                        let ping = build_frame(CMD_PING, seq, &[]);
                        seq = seq.wrapping_add(1);
                        let _ = p.write_all(&ping);
                        let _ = p.flush();
                        last_ping = Instant::now();
                        parser = FrameParser::new();
                        port = Some(p);
                        update_status(&app, &shared_status, true, Some(port_name), None);
                    }
                    Err(e) => {
                        update_status(&app, &shared_status, false, None, Some(e.to_string()));
                    }
                }
            }
        }

        // 2. Drain inbound commands
        while let Ok(cmd) = rx.try_recv() {
            match cmd {
                SerialCommand::Connect(opt) => {
                    preferred_port = opt;
                    port = None;
                    last_scan = Instant::now() - Duration::from_secs(5);
                    update_status(&app, &shared_status, false, None, None);
                }
                SerialCommand::SendFullFrame(raw) => {
                    if raw.len() == FRAME_BYTES {
                        let payload = pack_bitmap_payload(&raw);
                        send_on_port(&mut port, &app, &shared_status, CMD_FRAME_FULL, &mut seq, &payload);
                    }
                }
                SerialCommand::SendPartialFrame(raw) => {
                    if raw.len() == FRAME_BYTES {
                        let payload = pack_bitmap_payload(&raw);
                        send_on_port(&mut port, &app, &shared_status, CMD_FRAME_PARTIAL, &mut seq, &payload);
                    }
                }
                SerialCommand::SendRegion { x, y, w, h, data } => {
                    let packed = pack_bitmap_payload(&data);
                    let mut payload = Vec::with_capacity(8 + packed.len());
                    payload.extend_from_slice(&x.to_le_bytes());
                    payload.extend_from_slice(&y.to_le_bytes());
                    payload.extend_from_slice(&w.to_le_bytes());
                    payload.extend_from_slice(&h.to_le_bytes());
                    payload.extend_from_slice(&packed);
                    send_on_port(&mut port, &app, &shared_status, CMD_REGION_PARTIAL, &mut seq, &payload);
                }
                SerialCommand::CacheSleepWallpaper(raw) => {
                    if raw.len() == FRAME_BYTES {
                        let payload = pack_bitmap_payload(&raw);
                        send_on_port(&mut port, &app, &shared_status, CMD_CACHE_SLEEP_WP, &mut seq, &payload);
                    }
                }
                SerialCommand::EnterSleep(use_cached) => {
                    let payload = [if use_cached { 1u8 } else { 0u8 }];
                    send_on_port(&mut port, &app, &shared_status, CMD_ENTER_SLEEP, &mut seq, &payload);
                }
                SerialCommand::RequestTelemetry => {
                    send_on_port(&mut port, &app, &shared_status, CMD_GET_TELEMETRY, &mut seq, &[]);
                }
            }
        }

        // 3. Periodic heartbeat while connected
        if port.is_some() && last_ping.elapsed() >= HEARTBEAT_INTERVAL {
            send_on_port(&mut port, &app, &shared_status, CMD_PING, &mut seq, &[]);
            last_ping = Instant::now();
        }

        // 4. Read incoming device events (telemetry, button, ack)
        if let Some(p) = port.as_mut() {
            match p.read(&mut read_buf) {
                Ok(n) if n > 0 => {
                    for ev in parser.push(&read_buf[..n]) {
                        match ev {
                            DeviceEvent::Telemetry { temp_c, hum_rh, batt_pct, batt_mv, uptime_s } => {
                                let _ = app.emit("device-telemetry", TelemetryPayload {
                                    temp_c,
                                    hum_rh,
                                    batt_pct,
                                    batt_mv,
                                    uptime_s,
                                });
                            }
                            DeviceEvent::Button { key, event } => {
                                let key_str = match key {
                                    0 => "select",
                                    1 => "right",
                                    2 => "left",
                                    _ => "unknown",
                                };
                                let ev_str = match event {
                                    1 => "short",
                                    2 => "long",
                                    _ => "none",
                                };
                                let _ = app.emit("device-button", ButtonPayload {
                                    key: key_str.into(),
                                    event: ev_str.into(),
                                });
                            }
                            DeviceEvent::Ack { ack_cmd, ack_seq, status } => {
                                if status != 0 {
                                    let _ = app.emit(
                                        "device-status",
                                        DeviceStatus {
                                            connected: true,
                                            port_name: shared_status.lock().unwrap().port_name.clone(),
                                            last_error: Some(format!(
                                                "设备返回错误 ACK (cmd=0x{:02X}, seq={}, status={})",
                                                ack_cmd, ack_seq, status
                                            )),
                                        },
                                    );
                                }
                            }
                        }
                    }
                }
                Ok(_) => {}
                Err(ref e) if e.kind() == std::io::ErrorKind::TimedOut => {}
                Err(e) => {
                    port = None;
                    update_status(&app, &shared_status, false, None, Some(format!("串口断开: {}", e)));
                }
            }
        } else {
            thread::sleep(Duration::from_millis(50));
        }
    }
}

fn send_on_port(
    port: &mut Option<Box<dyn SerialPort>>,
    app: &AppHandle,
    shared_status: &Arc<Mutex<DeviceStatus>>,
    cmd: u8,
    seq: &mut u8,
    payload: &[u8],
) {
    let Some(p) = port.as_mut() else {
        return;
    };
    let frame = build_frame(cmd, *seq, payload);
    *seq = seq.wrapping_add(1);
    if let Err(e) = p.write_all(&frame).and_then(|_| p.flush()) {
        *port = None;
        update_status(app, shared_status, false, None, Some(format!("发送失败: {}", e)));
    }
}
