# SmartRoom Guardian

**ESP32-C3 smart environmental monitor and auto-lighting controller**
EGB 4143 Real-Time Embedded Systems, UTP, September 2026

The board reads temperature, humidity and light (DHT11 + LDR) and does three things with the readings:

- Turns the lamp on by itself when the room gets dark, and dims it to match.
- Runs the fan by itself when the room gets hot, with the speed set by how hot it is.
- Sends alerts for high temperature, high humidity, heat stress and a failed sensor.

You can watch and control it from:

- The ESP RainMaker app
- Amazon Alexa / Google Home
- The ESP Insights dashboard
- **My own custom mobile app** (Flutter, bonus challenge), in [`mobile_app/`](mobile_app)

Firmware updates are sent over the air through RainMaker.

---

## 1. Feature checklist

| Mandatory feature | Where it is done |
|---|---|
| Real-time monitoring and control (RainMaker) | `cloud/rmaker_app.c`, 5 devices / 30 params |
| Espressif Insights dashboard | `cloud/insights_app.c`: built-in metrics plus 7 custom metrics and 3 variables |
| FreeRTOS multitasking, event-driven | `tasks/*.c`: 8 tasks, 6 queues, 1 event group, 1 mutex, 3 SW timers, ISR |
| Push notifications | `tasks/notify_task.c` → `esp_rmaker_raise_alert()` |
| Voice assistant (Alexa / Google) | Standard device types: light, fan, switch, temp sensor |
| OTA firmware update | `esp_rmaker_ota_enable_default()` + `tasks/ota_task.c` supervisor, rollback on |
| Reset / re-handshake button | `tasks/button_task.c` (short / 3 s / 10 s press) |
| Automatic Wi-Fi recovery after power loss | NVS credentials + `tasks/conn_task.c` backoff supervisor |
| Non-blocking recovery | Event handlers → queue → supervisor task, timers instead of delays |
| **Bonus: custom mobile app** | `mobile_app/`: Flutter app. **MQTT** device → cloud, **HTTP REST** cloud → app |

The firmware has no `vTaskDelay()` loops. Every task blocks on a queue, a notification, an event bit or a timer.

---

## 2. Hardware

| Part | XIAO pin | GPIO | Notes |
|---|---|---|---|
| DHT11 DATA | D0 | GPIO2 | 10 kΩ pull-up to 3V3 (strapping pin, so it must idle HIGH) |
| LDR divider | D1 | GPIO3 | 3V3 – LDR – **GPIO3** – 10 kΩ – GND (ADC1_CH3) |
| Lamp LED | D2 | GPIO4 | 220 Ω series resistor, PWM brightness |
| Fan LED / MOSFET | D3 | GPIO5 | 220 Ω (or logic-level MOSFET gate for a real fan) |
| NET button | D4 | GPIO6 | To GND, internal pull-up. Reset / re-handshake |
| LOCAL button | D6 | GPIO21 | To GND, internal pull-up. Lamp toggle / mute (UART0 TX pin, free: console on USB) |
| OLED SDA | D8 | GPIO8 | SSD1306 128×32, address 0x3C |
| OLED SCL | D9 | GPIO9 | |
| Buzzer | D10 | GPIO10 | Driven through an NPN transistor (2N2222 / S8050), 1 kΩ to the base |

Power: USB-C 5 V. The XIAO's 3V3 rail feeds the DHT11, the LDR divider and the OLED.

---

## 3. Firmware build (ESP-IDF v5.2 or newer, no Arduino)

```bash
# one-time
git clone --recursive https://github.com/espressif/esp-rainmaker.git
export RMAKER_PATH=$PWD/esp-rainmaker

# project (run from the repository root)
idf.py set-target esp32c3
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

Components come from the ESP Component Registry (`main/idf_component.yml`). `app_network` and `app_insights` come from `$RMAKER_PATH/examples/common`.

### Source tree

The repository root is the ESP-IDF project. The custom app sits next to `main/` in its own folder. ESP-IDF only compiles `main/` and its components, so `mobile_app/` does not affect the firmware build.

```
smartroom-guardian/
├── CMakeLists.txt          RMAKER_PATH, PROJECT_VER
├── partitions.csv          2 × OTA slots (1.875 MB each), coredump, fctry
├── sdkconfig.defaults      C3, BLE prov, assisted claim + challenge-response, Insights, rollback
├── dependencies.lock       pinned component versions
├── main/                   FIRMWARE
│   ├── app_main.c          boot sequence
│   ├── app_config.h        pins, thresholds, priorities, stacks
│   ├── app_types.h         messages, event bits, RTOS handles
│   ├── app_state.c/h       mutex-protected shared state
│   ├── drivers/            dht11, ldr, ssd1306 (+font), buzzer, actuators
│   ├── cloud/              rmaker_app (node model, write-cb), insights_app
│   └── tasks/              sensor, cloud, notify, cmd (voice), ota, conn, button, display
└── mobile_app/             CUSTOM APP (Flutter, bonus)
    ├── pubspec.yaml        dependencies: http, shared_preferences
    ├── android/            Android project (Gradle)
    └── lib/
        ├── main.dart                     theme, session restore, first screen
        ├── services/rainmaker_api.dart   all REST calls, tokens, latency timing
        ├── models/node_state.dart        RainMaker JSON → typed values
        ├── screens/login_screen.dart     sign-in form
        ├── screens/dashboard_screen.dart polling, charts, controls, alerts
        └── widgets/                      metric_tile.dart, sparkline.dart
```

### RTOS design

| # | Task | Prio | Blocks on | Produces |
|---|---|---|---|---|
| 1 | sensor | 5 | notification from a software timer | `g_q_cloud`, `g_q_notify` (mailboxes), `g_q_cmd` |
| 2 | cloud | 4 | `EVT_MQTT_UP` + `g_q_cloud` | RainMaker param reports (deadband 0.3 °C / 2 % / 4 %) |
| 3 | notify | 4 | `g_q_notify` | push alerts, buzzer, Alert param |
| 4 | cmd (voice / remote) | 6 | `g_q_cmd` | LEDC outputs, param echo |
| 5 | ota | 3 | `g_q_ota` (RMAKER_OTA_EVENT) | `EVT_OTA_ACTIVE`, OLED, version-change alert |
| 6 | conn | 5 | `g_q_net` (Wi-Fi / IP / MQTT events) | backoff reconnect, `EVT_RESYNC` |
| 7 | button | 7 | `g_q_btn` (GPIO ISR) | `g_q_net`, `g_q_cmd`, reset APIs |
| 8 | display | 2 | notification, or a 1 s timeout | OLED |

Commands from the custom app arrive through the same RainMaker write callback as the RainMaker app and voice, so they go into `g_q_cmd` and only Task 4 drives the outputs.

---

## 4. First-time setup

1. Create a RainMaker account at <https://dashboard.rainmaker.espressif.com>. The same account is used by the RainMaker app, Alexa, Google and the custom app.
2. Flash the firmware. The serial monitor prints a QR code and the PoP (proof of possession).
3. Provision Wi-Fi over BLE with the **ESP RainMaker app** (one-time step). Scan the QR code. During provisioning the app also:
   - claims the device certificate for it (assisted claiming)
   - links the node to your account (challenge-response)
4. The node appears in the RainMaker app with its 5 devices.

### Voice assistants

- **Alexa**: in the Alexa app, enable the **ESP RainMaker** skill, sign in with your RainMaker account and discover devices.
  - "Alexa, turn on the lamp"
  - "Alexa, set fan speed to 3"
  - "Alexa, what's the room temperature?"
  - "Alexa, turn off the alarm"
- **Google Home**: go to Home app → **+** → Works with Google → **ESP RainMaker** → sign in.
  - "Hey Google, turn on the fan"
  - "Hey Google, set lamp to 40 percent"

### OTA demo

1. Change `PROJECT_VER` to `1.0.1` in `CMakeLists.txt`, then run `idf.py build`.
2. In the RainMaker Dashboard, go to **Firmware Images**, upload `build/smartroom_guardian.bin` and create an OTA job for the node.
3. The device then beeps, shows `OTA: downloading`, reboots and sends the push alert "Firmware updated OTA: 1.0.0 -> 1.0.1".

### ESP Insights

Go to the RainMaker Dashboard → Insights, then pick the node. You get:

- Heap, RSSI and reboot-reason graphs
- Custom `climate.*`, `light.*`, `sensor.dht_err` and `alerts.count` metrics
- `state.net`, `state.ota` and `state.alert` variables
- Error / warning logs and crash dumps

---

## 5. Custom mobile app (bonus challenge)

Instead of using only the RainMaker app, I built my own Android app in Flutter. The firmware did not change.

```
ESP32-C3 ──MQTT/TLS (8883)──► ESP RainMaker cloud (AWS IoT) ◄──HTTPS REST (443)── Flutter app
```

- **Device → cloud:** MQTT. The board publishes its parameters and receives set commands.
- **Cloud → app:** HTTP REST at `https://api.rainmaker.espressif.com/v1`.
- The phone and the board never talk directly. The cloud's stored parameters are the shared state.

### REST endpoints used

| Method | Path | Purpose |
|---|---|---|
| POST | `/login2` `{user_name, password}` | Sign in, returns access + refresh tokens |
| POST | `/login2` `{user_name, refreshtoken}` | Silent token refresh |
| GET | `/user/nodes?node_details=true` | Find the SmartRoom Guardian node |
| GET | `/user/nodes/params?node_id=…` | Read all parameters (every 5 s) |
| GET | `/user/nodes/status?node_id=…` | Online / offline (every 3rd poll) |
| PUT | `/user/nodes/params?node_id=…` | Send a command, e.g. `{"Lamp":{"Power":true}}` |

Every request sends the access token in the `Authorization` header. On a 401 the app refreshes the token once and retries.

### Features

- Login with the RainMaker account. The session is restored on the next launch.
- Live readings: temperature, humidity, heat index, light %, lux, comfort, day/night, online badge.
- Trend charts for the last ~10 minutes, with the alert limit drawn as a line.
- Controls: lamp power / brightness / auto, fan power / speed / auto, alarm arm / disarm.
- Threshold sliders: Temp High, Humidity High, Dark Level, Fan On Temp, Interval.
- Alert banner, vibration and sound when the board's Alert Count goes up.
- System card: RSSI, uptime, firmware version, REST round-trip time and last command latency.
- Polling pauses in the background to save battery.

### Build and run

Needs Flutter 3.x, the Android SDK, **JDK 17+** and **Android NDK 28.2.13676358**, plus an Android phone with USB debugging on.

```bash
cd mobile_app
flutter pub get
flutter devices          # the phone must be listed
flutter run              # install a debug build on the phone
flutter build apk        # release APK: build/app/outputs/flutter-apk/app-release.apk
```

Notes:

- If the build fails with `Unrecognized option: --enable-native-access`, Flutter is using Java 8. Install JDK 17+ and run `flutter config --jdk-dir "<jdk folder>"`.
- If the build stops because NDK 28.2.13676358 is missing, install it in Android Studio → SDK Manager → SDK Tools → Show Package Details → NDK (Side by side).
- On Xiaomi phones, turn on **Developer options → Install via USB**.
- Accounts created with Google sign-in have no password. Set one in the RainMaker app before logging in to the custom app.

### Limits

- The app polls every 5 s instead of receiving pushes, so changes can take a few seconds to appear.
- In-app alerts only fire while the app is open. RainMaker push notifications still cover the background.

---

## 6. Buttons

| Button | Press | Action |
|---|---|---|
| NET (GPIO6) | < 3 s | Re-handshake: drop and rejoin Wi-Fi, then a new DHCP lease and a new TLS/MQTT session |
| NET | 3–10 s | Wi-Fi reset: erase the credentials and reboot into provisioning |
| NET | ≥ 10 s | Factory reset |
| LOCAL (GPIO21) | < 1.5 s | Toggle the lamp (turns Auto off) |
| LOCAL | ≥ 1.5 s | Mute the active alarm, or toggle the fan if there is no alert |

---

## 7. Suggested commit history

1. `init: ESP-IDF project skeleton, partitions, sdkconfig`
2. `drivers: DHT11 single-wire driver with esp_timer start pulse`
3. `drivers: LDR ADC oneshot + calibration + lux model`
4. `drivers: SSD1306 I2C OLED + 5x7 font`
5. `drivers: LEDC lamp/fan + non-blocking buzzer`
6. `rtos: shared state mutex, queues, event group`
7. `tasks: sensor task with software timer`
8. `cloud: RainMaker node model and write callback`
9. `tasks: cloud reporting with deadband + heartbeat`
10. `tasks: push notification engine with hysteresis`
11. `tasks: command task + automation (daylight harvesting, auto fan)`
12. `tasks: connectivity supervisor + re-handshake button`
13. `cloud: ESP Insights custom metrics`
14. `ota: OTA supervisor + version-change alert (v1.0.1 test)`
15. `docs: report, schematic, acceptance tests`
16. `app: custom Flutter app (bonus), RainMaker REST dashboard and control`
