# SmartRoom Guardian â€“ Custom Mobile App (Bonus Challenge)

A Flutter app (Android / iOS) that replaces the ESP RainMaker app for day-to-day monitoring and control.

```
ESP32-C3 â”€â”€MQTT/TLSâ”€â”€â–º ESP RainMaker cloud â”€â”€HTTPS RESTâ”€â”€â–º this app
         â—„â”€â”€MQTT/TLSâ”€â”€                     â—„â”€â”€HTTPS RESTâ”€â”€
```

## Features

- Signs in with your RainMaker account. The session is remembered, and the access token refreshes automatically.
- Live tiles for temperature with heat index, humidity with comfort level, and light with lux and day/night. They refresh every 5 s.
- Ten-minute trend charts for temperature, humidity and light, each with a dashed line at its threshold.
- Controls for the lamp (power, brightness, auto mode), the fan (power, speed 0â€“5, auto mode) and arming the alarm.
- Sliders for the thresholds (Temp High, Humidity High, Dark Level, Fan On Temp) and the sample interval.
- When the board raises a new alert, the app shows an orange banner, vibrates and plays the alert sound.
- An online/offline indicator, plus firmware version, RSSI and uptime.
- The time of each REST round trip, which can be used for the performance analysis.

## REST endpoints used

| Method | Endpoint | Purpose |
|---|---|---|
| POST | `/v1/login2` | Sign in / refresh token |
| GET | `/v1/user/nodes?node_details=true` | Node list + params + connectivity |
| GET | `/v1/user/nodes/params?node_id=â€¦` | Live values (every 5 s) |
| GET | `/v1/user/nodes/status?node_id=â€¦` | Online / offline (every 15 s) |
| PUT | `/v1/user/nodes/params?node_id=â€¦` | Control, e.g. `{"Lamp":{"Power":true}}` |

## Build

```powershell
cd mobile_app
flutter create . --platforms=android,ios --project-name smartroom_guardian_app
Remove-Item test\widget_test.dart
flutter pub get
flutter run                     # phone connected with USB debugging
flutter build apk --release     # installable APK in build\app\outputs\flutter-apk\
```

Only `http` and `shared_preferences` are used, so no Gradle or manifest edits are needed. Flutter's Android template already includes the INTERNET permission in release builds.

## Notes

- **Account type.** The app signs in with an email and password. If your RainMaker account was created with Google, GitHub or Apple sign-in, set a password first: use **Forgot password** on the RainMaker dashboard.
- **One-time setup.** Wi-Fi provisioning and linking the board to your account are still done once with the RainMaker app over BLE (assisted claiming). After that, this app handles everything.
- **Alerts.** In-app alerts appear while the app is open. Background push notifications still come from the RainMaker push service.

## Structure

```
lib/
â”œâ”€â”€ main.dart                       entry, session restore, theme
â”œâ”€â”€ models/node_state.dart          typed RainMaker param model
â”œâ”€â”€ services/rainmaker_api.dart     REST client, token refresh, latency
â”œâ”€â”€ screens/login_screen.dart       sign-in
â”œâ”€â”€ screens/dashboard_screen.dart   monitoring, control, thresholds, alerts
â””â”€â”€ widgets/
    â”œâ”€â”€ metric_tile.dart            value tile
    â””â”€â”€ sparkline.dart              trend chart
```
