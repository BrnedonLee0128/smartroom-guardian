# SmartRoom Guardian · Custom Mobile App (Bonus Challenge)

My own Android app for the SmartRoom Guardian board, built with Flutter.
It replaces the ESP RainMaker phone app for monitoring and control.

| | |
|---|---|
| Course | EGB 4143 Real-Time Embedded Systems, UTP |
| Bonus requirement | Custom app: **MQTT** device → cloud, **HTTP REST** cloud → app |
| Platform | Android (Flutter 3 · Dart 3 · Material 3) |
| Download | [Latest APK (GitHub Releases)](https://github.com/BrnedonLee0128/smartroom-guardian/releases/latest) |
| Firmware | Repository root ([`../main/`](../main)) |

---

## 1. How it works

```
ESP32-C3 ──MQTT/TLS (8883)──► ESP RainMaker cloud (AWS IoT) ◄──HTTPS REST (443)── this app
```

- **Device → cloud (MQTT):** the board publishes its parameters and receives set commands. The firmware was not changed for this app.
- **Cloud → app (HTTP REST):** the app reads and writes the same parameters through `https://api.rainmaker.espressif.com/v1`.
- The phone and the board never talk directly. The cloud's stored parameters are the shared state.
- An app command goes through the firmware's RainMaker write callback into `g_q_cmd`. Task 4 then drives the output, exactly like a command from the RainMaker app or voice.

---

## 2. Features

| Screen / part | What it does |
|---|---|
| Login | Email + password of the RainMaker account. Session is saved and restored on the next launch |
| Live readings | Temperature, humidity, heat index, light %, lux, comfort, day / night, online badge |
| Trend charts | Last ~10 min (120 samples) for temperature, humidity and light, with the alert limit drawn as a line |
| Controls | Lamp power / brightness / auto, fan power / speed / auto, alarm arm / disarm |
| Thresholds | Sliders for Temp High, Humidity High, Dark Level, Fan On Temp, Interval |
| Alerts | Banner, vibration and sound when the board's `Alert Count` goes up |
| System card | RSSI, uptime, firmware version, REST round-trip time, last command latency |
| Battery saving | Polling pauses when the app is in the background |

---

## 3. REST endpoints used

| Method | Path | Purpose |
|---|---|---|
| POST | `/login2` `{user_name, password}` | Sign in, returns access + refresh tokens |
| POST | `/login2` `{user_name, refreshtoken}` | Silent token refresh |
| GET | `/user/nodes?node_details=true` | Find the SmartRoom Guardian node |
| GET | `/user/nodes/params?node_id=…` | Read all parameters (every 5 s) |
| GET | `/user/nodes/status?node_id=…` | Online / offline (every 3rd poll, ~15 s) |
| PUT | `/user/nodes/params?node_id=…` | Send a command, e.g. `{"Lamp":{"Power":true}}` |

- Every request sends the access token in the `Authorization` header.
- On a `401` the app refreshes the token once and retries, so the session does not drop back to the login screen.
- If `/login2` is not available the app falls back to `/login`.

### Example command

```http
PUT /v1/user/nodes/params?node_id=<node id>
Authorization: <access token>
Content-Type: application/json

{"Fan": {"Power": true, "Speed": 3}}
```

---

## 4. What happens when it runs

1. **Restore session.** On launch the app looks for a saved refresh token. If found it signs in silently, otherwise it shows the login screen.
2. **Find the node.** Lists the account's nodes, picks SmartRoom Guardian and remembers its node ID.
3. **Poll every 5 s.** GETs the parameters, parses the JSON into a typed `NodeState` and redraws.
4. **Keep history.** Each sample joins a 120-point buffer that feeds the trend charts.
5. **Send commands.** A switch or slider sends an HTTP PUT straight away and times it.
6. **Detect alerts.** If `Alert Count` rises between two polls: banner, vibration and sound.
7. **Save battery.** Polling stops in the background and resumes when the app returns.

---

## 5. Code structure

```
mobile_app/
├── pubspec.yaml                      dependencies: http, shared_preferences
├── android/                          Android project (Gradle Kotlin DSL)
└── lib/
    ├── main.dart                     app entry, Material 3 light/dark theme, session restore
    ├── services/
    │   └── rainmaker_api.dart        all HTTP calls, tokens, refresh, latency stopwatch
    ├── models/
    │   └── node_state.dart           RainMaker JSON → typed values per device
    ├── screens/
    │   ├── login_screen.dart         sign-in form
    │   └── dashboard_screen.dart     polling timer, history, controls, alerts, lifecycle
    └── widgets/
        ├── metric_tile.dart          reading tiles
        └── sparkline.dart            trend charts (CustomPainter)
```

RainMaker device and parameter names used by the app (must match the firmware):

| Device | Parameters |
|---|---|
| Room Temperature | Temperature |
| Lamp | Power, Brightness, Auto |
| Fan | Power, Speed, Auto |
| Alarm | Power |
| Climate Monitor | Humidity, Heat Index, Light, Lux, Comfort, Daylight, Alert, Alert Count, Temp High, Humidity High, Dark Level, Fan On Temp, Interval, RSSI, Uptime, Firmware, Status |

---

## 6. Install

### Option A: APK (no build needed)

1. Download the APK from [Releases](https://github.com/BrnedonLee0128/smartroom-guardian/releases/latest) on the phone.
2. Allow **Install unknown apps** for the browser or file manager when asked.
3. Open the APK and install.
4. Log in with the RainMaker account that owns the board.

### Option B: build from source

Requirements:

- Flutter 3.x (tested on 3.50)
- Android SDK + **Android NDK 28.2.13676358**
- **JDK 17 or newer** (tested with OpenJDK 21)
- An Android phone with USB debugging on

```bash
cd mobile_app
flutter pub get
flutter devices                # the phone must be listed
flutter run                    # debug build on the phone
flutter build apk --release    # build/app/outputs/flutter-apk/app-release.apk
```

---

## 7. Troubleshooting

| Problem | Fix |
|---|---|
| `Target file "lib\main.dart" not found` | Run the command inside `mobile_app/`, and check `lib/` exists |
| `Unrecognized option: --enable-native-access` | Flutter is using Java 8. Install JDK 17+ and run `flutter config --jdk-dir "<jdk folder>"` |
| `sdkmanager did not install NDK 28.2.13676358` | Android Studio → SDK Manager → SDK Tools → Show Package Details → NDK (Side by side) → 28.2.13676358 |
| `INSTALL_FAILED_USER_RESTRICTED` (Xiaomi) | Developer options → turn on **Install via USB** |
| Login fails with a Google-sign-in account | That account has no password. Set one in the RainMaker app first |
| Dashboard empty / "no node found" | The board must be added to the same RainMaker account first (provision with the ESP RainMaker app) |
| Values stop updating | Check the online badge; if Offline, the board has lost Wi-Fi or power |

---

## 8. Tests and results

| Test | What I do | Expected | Result |
|---|---|---|---|
| AT-24 | Sign in | Dashboard opens and finds the node | PASS |
| AT-25 | Compare with RainMaker app and OLED | Values match, refresh within ~5 s | PASS |
| AT-26 | Toggle lamp, set brightness 30 % | LED responds; RainMaker app agrees | PASS |
| AT-27 | Change fan speed; arm / disarm alarm | Fan LED and buzzer follow | PASS |
| AT-28 | Move the Temp High slider | New limit shows in RainMaker app | PASS |
| AT-29 | Warm the DHT11 past Temp High | Banner, vibration, sound | PASS |
| AT-30 | Unplug the board | Badge → Offline, then Online again | PASS |
| AT-31 | Close and reopen the app | Opens straight to the dashboard | PASS |

| Measurement | Target | Measured |
|---|---|---|
| REST round-trip (GET params) | < 1000 ms | 993 ms |
| Command latency (PUT) | < 2000 ms | 954 ms |
| Data refresh period | – | 5 s (design value) |

Most of the round-trip is the HTTPS trip from Malaysia to the RainMaker cloud, so it is network-bound rather than app-bound.

---

## 9. Limitations

- The app polls instead of receiving pushes, so a change can take up to ~5 s to appear (plus the board's own report interval).
- In-app alerts only fire while the app is open. RainMaker push notifications still cover the background.
- Android only. An iOS build would need a Mac and an Apple developer account.

Future work: background notifications through Firebase Cloud Messaging, and an iOS build.
