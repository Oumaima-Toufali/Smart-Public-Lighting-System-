# 🌟 Intelligent Adaptive Public Lighting System

[![ESP32](https://img.shields.io/badge/ESP32-Espressif-red.svg)](https://www.espressif.com/)
[![Arduino](https://img.shields.io/badge/Arduino-Framework-blue.svg)](https://www.arduino.cc/)
[![ThingsBoard](https://img.shields.io/badge/ThingsBoard-IoT%20Platform-orange.svg)](https://thingsboard.io/)
[![License](https://img.shields.io/badge/License-MIT-green.svg)](LICENSE)

> An energy-efficient IoT-based smart lighting system achieving **up to 72% energy savings** using motion detection and ambient light sensing, with real-time cloud monitoring via ThingsBoard.

![System Architecture](docs/images/prototype_maquette.jpeg)

---

## 📋 Overview

This project implements an **intelligent public lighting system** designed to reduce energy consumption while maintaining safety and usability.

### Core Principle (Simplified & Efficient Logic)

```

LED = (Darkness detected) AND (Motion detected)

````

The light turns ON **only if both conditions are true**:
- Ambient light is below the LDR threshold
- Motion is detected within a configurable hold time

This minimal logic significantly improves reliability and energy efficiency.

---

## ✨ Features

### 🔧 Core Functionality
- PIR-based motion detection with debounce
- LDR ambient light sensing with adaptive filtering
- Smooth PWM LED dimming (0–100%)
- Real-time energy consumption estimation (kWh)
- Local autonomous operation (offline capable)

### ☁️ Cloud Integration (ThingsBoard)
- MQTT telemetry (sensor data & system state)
- Remote configuration via RPC
- Real-time dashboards and historical charts
- Energy monitoring and analytics

### 🛡️ Reliability & Safety
- Watchdog timer (60s)
- WiFi & MQTT auto-reconnection
- EEPROM persistence of configuration
- Robust state machine architecture

---

## 🔧 Hardware Requirements

| Component | Quantity |
|---------|----------|
| ESP32-WROOM-32 | 1 |
| PIR Sensor (HC-SR501) | 1 |
| LDR (Photoresistor) | 1 |
| LED + 220Ω resistor | 1 |
| 10kΩ resistor (LDR divider) | 1 |
| Breadboard & jumpers | — |

---

## 💻 Software Requirements

- Arduino IDE 2.x or PlatformIO
- ESP32 Arduino Core ≥ 3.0.0
- Libraries:
  - `PubSubClient`
  - `ArduinoJson`
  - `EEPROM`
  - `WiFi`
  - `time.h`
  - `esp_task_wdt.h`

---

## 📐 Pin Configuration

| ESP32 Pin | Function |
|----------|----------|
| GPIO34 | LDR analog input |
| GPIO4  | PIR digital input |
| GPIO17 | LED PWM output |
| 3V3 / GND | Sensors power |

---

## 🚀 Installation

### 1️⃣ Clone the Repository
```bash
git clone https://github.com/Oumaima-Toufali/Smart-Lighting-IoT.git
cd Smart-Lighting-IoT
````

### 2️⃣ Configure WiFi & ThingsBoard

Edit in `main.cpp`:

```cpp
const char* WIFI_SSID = "YOUR_WIFI";
const char* WIFI_PASSWORD = "YOUR_PASSWORD";

const char* TB_SERVER = "eu.thingsboard.cloud";
const char* TB_TOKEN  = "YOUR_DEVICE_TOKEN";
const int TB_PORT = 1883;
```

### 3️⃣ Upload Firmware

* Board: **ESP32 Dev Module**
* Baud rate: **115200**
* Upload and open Serial Monitor

---

## 🎮 Operating Modes

| Mode      | Description               | Brightness   |
| --------- | ------------------------- | ------------ |
| AUTO      | Standard detection        | 100%         |
| ECO       | Energy saving             | 60%          |
| SECURITY  | Low visibility mode       | 30%          |
| FULL_AUTO | Adaptive based on traffic | 60–100%      |
| MANUAL    | Remote override           | User-defined |

---

## 📊 Telemetry (ThingsBoard)

### Real-Time Telemetry

```json
{
  "ldr": 820,
  "pir": 1,
  "bright": 60,
  "target": 60,
  "mode": 1,
  "dark": 1,
  "motion": 1,
  "freq": 2.5,
  "rssi": -47
}
```

### Periodic Statistics (Telemetry)

```json
{
  "energy_kwh": 0.132,
  "uptime_h": 14,
  "motion_count": 512,
  "on_time_min": 83,
  "heap": 180000
}
```

> ⚠️ `energy_kwh` is sent as **telemetry** to allow charts and historical analysis.

---

## 🔌 RPC Commands

| Command         | Description               |
| --------------- | ------------------------- |
| `setMode`       | Change operating mode     |
| `setBrightness` | Manual brightness (0–100) |
| `setThreshold`  | LDR threshold             |
| `setHoldTime`   | Motion hold time          |
| `calibrate`     | Auto LDR calibration      |
| `reset`         | Reboot ESP32              |
| `resetEEPROM`   | Factory reset             |

Example:

```json
{
  "method": "setMode",
  "params": 1
}
```

---

## 💰 Energy Savings

| Mode      | Energy Savings |
| --------- | -------------- |
| AUTO      | ~58%           |
| ECO       | **~72%**       |
| SECURITY  | ~45%           |
| FULL_AUTO | ~65%           |

Example (1 lamp):

* Traditional: **43.8 kWh/year**
* Smart ECO: **12.3 kWh/year**
* Savings: **≈ 72%**

---

## 🐛 Troubleshooting

* **LED OFF at night** → Increase LDR threshold
* **LED always ON** → Check manual mode or LDR wiring
* **WiFi fails** → Ensure 2.4GHz network
* **No data in TB** → Verify access token & MQTT port

---

## 📄 License

MIT License © 2025 **Oumaima Toufali**

---

## 👤 Author

**Oumaima Toufali**
🎓 3rd Year Engineering Student – Data Science & Cloud Computing
🏫 ENSAO – Mohammed First University, Morocco

* GitHub: [https://github.com/Oumaima-Toufali](https://github.com/Oumaima-Toufali)
* Email: [oumaima.toufali@etu.uae.ac.ma](mailto:oumaima.toufali@etu.uae.ac.ma)

---

## ⭐ Acknowledgments

* Professor K. Azghiou
* ENSAO
* ThingsBoard Team
* Espressif Systems
* Arduino Community

---

### ⭐ If you find this project useful, give it a star!
```
