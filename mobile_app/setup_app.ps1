# setup_app.ps1 - writes every SmartRoom Guardian app file into the current folder
# Usage: cd ...\smartroom_guardian\mobile_app ; powershell -ExecutionPolicy Bypass -File .\setup_app.ps1
$ErrorActionPreference = 'Stop'
$root = (Get-Location).Path
New-Item -ItemType Directory -Force lib, lib\services, lib\models, lib\screens, lib\widgets | Out-Null
if (Test-Path lib\services\notification_service.dart) { Remove-Item lib\services\notification_service.dart }
$utf8 = New-Object System.Text.UTF8Encoding($false)

# ---- pubspec.yaml
$c = @'
name: smartroom_guardian_app
description: Custom mobile app for SmartRoom Guardian (ESP RainMaker REST API) - EGB 4143 bonus challenge.
publish_to: "none"
version: 1.0.0+1

environment:
  sdk: ">=3.5.0 <4.0.0"

dependencies:
  flutter:
    sdk: flutter
  http: ^1.2.2
  shared_preferences: ^2.3.2

dev_dependencies:
  flutter_test:
    sdk: flutter
  flutter_lints: ^5.0.0

flutter:
  uses-material-design: true
'@
[IO.File]::WriteAllText((Join-Path $root 'pubspec.yaml'), $c + "`n", $utf8)
Write-Host 'wrote pubspec.yaml'

# ---- README.md
$c = @'
# SmartRoom Guardian – Custom Mobile App (Bonus Challenge)

A Flutter app (Android / iOS) that replaces the ESP RainMaker app for day-to-day monitoring and control.

```
ESP32-C3 ──MQTT/TLS──► ESP RainMaker cloud ──HTTPS REST──► this app
         ◄──MQTT/TLS──                     ◄──HTTPS REST──
```

## Features

- Signs in with your RainMaker account. The session is remembered, and the access token refreshes automatically.
- Live tiles for temperature with heat index, humidity with comfort level, and light with lux and day/night. They refresh every 5 s.
- Ten-minute trend charts for temperature, humidity and light, each with a dashed line at its threshold.
- Controls for the lamp (power, brightness, auto mode), the fan (power, speed 0–5, auto mode) and arming the alarm.
- Sliders for the thresholds (Temp High, Humidity High, Dark Level, Fan On Temp) and the sample interval.
- When the board raises a new alert, the app shows an orange banner, vibrates and plays the alert sound.
- An online/offline indicator, plus firmware version, RSSI and uptime.
- The time of each REST round trip, which can be used for the performance analysis.

## REST endpoints used

| Method | Endpoint | Purpose |
|---|---|---|
| POST | `/v1/login2` | Sign in / refresh token |
| GET | `/v1/user/nodes?node_details=true` | Node list + params + connectivity |
| GET | `/v1/user/nodes/params?node_id=…` | Live values (every 5 s) |
| GET | `/v1/user/nodes/status?node_id=…` | Online / offline (every 15 s) |
| PUT | `/v1/user/nodes/params?node_id=…` | Control, e.g. `{"Lamp":{"Power":true}}` |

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
├── main.dart                       entry, session restore, theme
├── models/node_state.dart          typed RainMaker param model
├── services/rainmaker_api.dart     REST client, token refresh, latency
├── screens/login_screen.dart       sign-in
├── screens/dashboard_screen.dart   monitoring, control, thresholds, alerts
└── widgets/
    ├── metric_tile.dart            value tile
    └── sparkline.dart              trend chart
```
'@
[IO.File]::WriteAllText((Join-Path $root 'README.md'), $c + "`n", $utf8)
Write-Host 'wrote README.md'

# ---- lib/main.dart
$c = @'
// main.dart - SmartRoom Guardian custom mobile app (EGB 4143 bonus challenge)
//
// Replaces the ESP RainMaker app for monitoring and control:
//   ESP32-C3 --MQTT/TLS--> RainMaker cloud --HTTPS REST--> this app
import 'package:flutter/material.dart';

import 'screens/dashboard_screen.dart';
import 'screens/login_screen.dart';
import 'services/rainmaker_api.dart';

Future<void> main() async {
  WidgetsFlutterBinding.ensureInitialized();
  final api = RainMakerApi();
  final restored = await api.restoreSession();
  runApp(SmartRoomApp(api: api, loggedIn: restored));
}

class SmartRoomApp extends StatelessWidget {
  final RainMakerApi api;
  final bool loggedIn;
  const SmartRoomApp({super.key, required this.api, required this.loggedIn});

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      title: 'SmartRoom Guardian',
      debugShowCheckedModeBanner: false,
      theme: ThemeData(useMaterial3: true, colorSchemeSeed: Colors.teal, brightness: Brightness.light),
      darkTheme: ThemeData(useMaterial3: true, colorSchemeSeed: Colors.teal, brightness: Brightness.dark),
      home: loggedIn ? DashboardScreen(api: api) : LoginScreen(api: api),
    );
  }
}
'@
[IO.File]::WriteAllText((Join-Path $root 'lib\main.dart'), $c + "`n", $utf8)
Write-Host 'wrote lib/main.dart'

# ---- lib/services/rainmaker_api.dart
$c = @'
// rainmaker_api.dart - ESP RainMaker public REST API client
//
// Device -> cloud : MQTT over TLS (firmware, esp_rainmaker component)
// Cloud  -> app   : HTTPS REST (this file)
//
// Endpoints (base https://api.rainmaker.espressif.com/v1):
//   POST /login2                        {user_name, password}      -> tokens
//   POST /login2                        {user_name, refreshtoken}  -> new access token
//   GET  /user/nodes?node_details=true                             -> nodes, config, params, status
//   GET  /user/nodes/params?node_id=X                              -> current params
//   PUT  /user/nodes/params?node_id=X   {"Lamp":{"Power":true}}    -> control
//   GET  /user/nodes/status?node_id=X                              -> online / offline
//
// /login2 falls back to /login automatically on older deployments.
import 'dart:async';
import 'dart:convert';

import 'package:http/http.dart' as http;
import 'package:shared_preferences/shared_preferences.dart';

class RainMakerException implements Exception {
  final String message;
  final int? status;
  RainMakerException(this.message, [this.status]);
  @override
  String toString() => status == null ? message : '$message (HTTP $status)';
}

class NodeInfo {
  final String id;
  final String name;
  final String type;
  final String fwVersion;
  final bool online;
  final Map<String, dynamic> params;

  NodeInfo({
    required this.id,
    required this.name,
    required this.type,
    required this.fwVersion,
    required this.online,
    required this.params,
  });
}

class RainMakerApi {
  static const String _base = 'https://api.rainmaker.espressif.com/v1';
  static const Duration _timeout = Duration(seconds: 15);

  String? _user;
  String? _accessToken;
  String? _refreshToken;
  DateTime _expiry = DateTime.fromMillisecondsSinceEpoch(0);

  /// Duration of the last REST round trip, shown in the app (useful for performance analysis).
  Duration lastLatency = Duration.zero;

  String? get user => _user;

  // ------------------------------------------------------------------
  // Authentication
  // ------------------------------------------------------------------
  Future<void> login(String user, String password) async {
    final j = await _postLogin({'user_name': user, 'password': password});
    _user = user;
    _accessToken = j['accesstoken'] as String;
    _refreshToken = j['refreshtoken'] as String?;
    _expiry = DateTime.now().add(const Duration(minutes: 55));
    await _persist();
  }

  Future<bool> restoreSession() async {
    final p = await SharedPreferences.getInstance();
    _user = p.getString('rm_user');
    _refreshToken = p.getString('rm_refresh');
    if (_user == null || _refreshToken == null) return false;
    try {
      await _refresh();
      return true;
    } catch (_) {
      return false;
    }
  }

  Future<void> logout() async {
    _user = null;
    _accessToken = null;
    _refreshToken = null;
    final p = await SharedPreferences.getInstance();
    await p.remove('rm_user');
    await p.remove('rm_refresh');
    await p.remove('rm_node');
  }

  Future<void> _refresh() async {
    if (_refreshToken == null || _user == null) {
      throw RainMakerException('Not logged in');
    }
    final j = await _postLogin({'user_name': _user, 'refreshtoken': _refreshToken});
    _accessToken = j['accesstoken'] as String;
    _expiry = DateTime.now().add(const Duration(minutes: 55));
  }

  Future<Map<String, dynamic>> _postLogin(Map<String, dynamic> body) async {
    final enc = jsonEncode(body);
    http.Response r = await http
        .post(Uri.parse('$_base/login2'), headers: _jsonHeaders(), body: enc)
        .timeout(_timeout);
    if (r.statusCode == 404) {
      r = await http
          .post(Uri.parse('$_base/login'), headers: _jsonHeaders(), body: enc)
          .timeout(_timeout);
    }
    final j = _decode(r);
    if (r.statusCode != 200 || j['accesstoken'] == null) {
      throw RainMakerException(j['description']?.toString() ?? 'Login failed', r.statusCode);
    }
    return j;
  }

  Future<void> _ensureToken() async {
    if (_accessToken == null || DateTime.now().isAfter(_expiry)) {
      await _refresh();
    }
  }

  Future<void> _persist() async {
    final p = await SharedPreferences.getInstance();
    if (_user != null) await p.setString('rm_user', _user!);
    if (_refreshToken != null) await p.setString('rm_refresh', _refreshToken!);
  }

  // ------------------------------------------------------------------
  // Nodes / params
  // ------------------------------------------------------------------
  Future<List<NodeInfo>> listNodes() async {
    final j = await _get('/user/nodes?node_details=true');
    final list = (j['node_details'] as List?) ?? const [];
    return list.map<NodeInfo>((n) {
      final m = n as Map<String, dynamic>;
      final info = (m['config']?['info'] as Map?) ?? const {};
      final conn = (m['status']?['connectivity'] as Map?) ?? const {};
      return NodeInfo(
        id: m['id'] as String,
        name: (info['name'] ?? 'Node').toString(),
        type: (info['type'] ?? '').toString(),
        fwVersion: (info['fw_version'] ?? '').toString(),
        online: conn['connected'] == true,
        params: (m['params'] as Map<String, dynamic>?) ?? <String, dynamic>{},
      );
    }).toList();
  }

  Future<Map<String, dynamic>> getParams(String nodeId) => _get('/user/nodes/params?node_id=$nodeId');

  Future<bool> isOnline(String nodeId) async {
    final j = await _get('/user/nodes/status?node_id=$nodeId');
    return j['connectivity']?['connected'] == true;
  }

  /// payload example: {"Lamp": {"Power": true, "Brightness": 60}}
  Future<void> setParams(String nodeId, Map<String, dynamic> payload, {bool retried = false}) async {
    await _ensureToken();
    final sw = Stopwatch()..start();
    final r = await http
        .put(Uri.parse('$_base/user/nodes/params?node_id=$nodeId'),
            headers: _authHeaders(), body: jsonEncode(payload))
        .timeout(_timeout);
    lastLatency = sw.elapsed;
    if (r.statusCode == 401 && !retried) {
      await _refresh();
      return setParams(nodeId, payload, retried: true);
    }
    final j = _decode(r);
    if (r.statusCode != 200) {
      throw RainMakerException(j['description']?.toString() ?? 'Command failed', r.statusCode);
    }
  }

  Future<void> rememberNode(String nodeId) async {
    final p = await SharedPreferences.getInstance();
    await p.setString('rm_node', nodeId);
  }

  Future<String?> rememberedNode() async {
    final p = await SharedPreferences.getInstance();
    return p.getString('rm_node');
  }

  // ------------------------------------------------------------------
  // helpers
  // ------------------------------------------------------------------
  Future<Map<String, dynamic>> _get(String path, {bool retried = false}) async {
    await _ensureToken();
    final sw = Stopwatch()..start();
    final r = await http.get(Uri.parse('$_base$path'), headers: _authHeaders()).timeout(_timeout);
    lastLatency = sw.elapsed;
    if (r.statusCode == 401 && !retried) {
      await _refresh();
      return _get(path, retried: true);
    }
    final j = _decode(r);
    if (r.statusCode != 200) {
      throw RainMakerException(j['description']?.toString() ?? 'Request failed', r.statusCode);
    }
    return j;
  }

  Map<String, String> _jsonHeaders() => {'Content-Type': 'application/json'};

  Map<String, String> _authHeaders() => {
        'Content-Type': 'application/json',
        'Authorization': _accessToken ?? '',
      };

  Map<String, dynamic> _decode(http.Response r) {
    try {
      final d = jsonDecode(utf8.decode(r.bodyBytes));
      return d is Map<String, dynamic> ? d : <String, dynamic>{'data': d};
    } catch (_) {
      return <String, dynamic>{'description': r.body};
    }
  }
}
'@
[IO.File]::WriteAllText((Join-Path $root 'lib\services\rainmaker_api.dart'), $c + "`n", $utf8)
Write-Host 'wrote lib/services/rainmaker_api.dart'

# ---- lib/models/node_state.dart
$c = @'
// node_state.dart - typed view of the SmartRoom Guardian parameter tree
//
// GET /user/nodes/params returns:
// {
//   "Room Temperature": {"Name": "...", "Temperature": 28.4},
//   "Lamp":   {"Name": "...", "Power": true, "Brightness": 70, "Auto": true},
//   "Fan":    {"Name": "...", "Power": false, "Speed": 3, "Auto": true},
//   "Alarm":  {"Name": "...", "Power": true},
//   "Climate Monitor": {"Humidity": 65.0, "Heat Index": 30.1, "Light": 42, "Lux": 120,
//       "Comfort": "Comfortable", "Daylight": "Day", "Alert": "None", "Alert Count": 0,
//       "Temp High": 32.0, "Humidity High": 80, "Dark Level": 25, "Fan On Temp": 30.0,
//       "Interval": 5, "RSSI": -55, "Uptime": 1234, "Firmware": "1.0.1", "Status": "..."}
// }

class Dev {
  static const temp = 'Room Temperature';
  static const lamp = 'Lamp';
  static const fan = 'Fan';
  static const alarm = 'Alarm';
  static const mon = 'Climate Monitor';
}

double _d(dynamic v, [double def = 0]) => v is num ? v.toDouble() : def;
int _i(dynamic v, [int def = 0]) => v is num ? v.round() : def;
bool _b(dynamic v, [bool def = false]) => v is bool ? v : def;
String _s(dynamic v, [String def = '']) => v is String ? v : def;

class NodeState {
  final double temperature;
  final double humidity;
  final double heatIndex;
  final int light;
  final int lux;
  final String comfort;
  final String daylight;
  final String alert;
  final int alertCount;

  final bool lampOn;
  final int lampBrightness;
  final bool lampAuto;
  final bool fanOn;
  final int fanSpeed;
  final bool fanAuto;
  final bool alarmArmed;

  final double tempHigh;
  final int humHigh;
  final int darkLevel;
  final double fanOnTemp;
  final int interval;

  final int rssi;
  final int uptime;
  final String firmware;
  final String status;

  const NodeState({
    this.temperature = 0,
    this.humidity = 0,
    this.heatIndex = 0,
    this.light = 0,
    this.lux = 0,
    this.comfort = 'Unknown',
    this.daylight = 'Unknown',
    this.alert = 'None',
    this.alertCount = 0,
    this.lampOn = false,
    this.lampBrightness = 0,
    this.lampAuto = false,
    this.fanOn = false,
    this.fanSpeed = 0,
    this.fanAuto = false,
    this.alarmArmed = false,
    this.tempHigh = 32,
    this.humHigh = 80,
    this.darkLevel = 25,
    this.fanOnTemp = 30,
    this.interval = 5,
    this.rssi = 0,
    this.uptime = 0,
    this.firmware = '',
    this.status = '',
  });

  factory NodeState.fromParams(Map<String, dynamic> p) {
    Map<String, dynamic> dev(String n) => (p[n] as Map<String, dynamic>?) ?? const {};
    final t = dev(Dev.temp), l = dev(Dev.lamp), f = dev(Dev.fan), a = dev(Dev.alarm), m = dev(Dev.mon);
    return NodeState(
      temperature: _d(t['Temperature']),
      humidity: _d(m['Humidity']),
      heatIndex: _d(m['Heat Index']),
      light: _i(m['Light']),
      lux: _i(m['Lux']),
      comfort: _s(m['Comfort'], 'Unknown'),
      daylight: _s(m['Daylight'], 'Unknown'),
      alert: _s(m['Alert'], 'None'),
      alertCount: _i(m['Alert Count']),
      lampOn: _b(l['Power']),
      lampBrightness: _i(l['Brightness']),
      lampAuto: _b(l['Auto']),
      fanOn: _b(f['Power']),
      fanSpeed: _i(f['Speed']),
      fanAuto: _b(f['Auto']),
      alarmArmed: _b(a['Power']),
      tempHigh: _d(m['Temp High'], 32),
      humHigh: _i(m['Humidity High'], 80),
      darkLevel: _i(m['Dark Level'], 25),
      fanOnTemp: _d(m['Fan On Temp'], 30),
      interval: _i(m['Interval'], 5),
      rssi: _i(m['RSSI']),
      uptime: _i(m['Uptime']),
      firmware: _s(m['Firmware']),
      status: _s(m['Status']),
    );
  }

  String get uptimeText {
    final h = uptime ~/ 3600, mi = (uptime ~/ 60) % 60, s = uptime % 60;
    String two(int v) => v.toString().padLeft(2, '0');
    return '${two(h)}:${two(mi)}:${two(s)}';
  }
}
'@
[IO.File]::WriteAllText((Join-Path $root 'lib\models\node_state.dart'), $c + "`n", $utf8)
Write-Host 'wrote lib/models/node_state.dart'

# ---- lib/screens/login_screen.dart
$c = @'
// login_screen.dart - RainMaker account sign-in
import 'package:flutter/material.dart';

import '../services/rainmaker_api.dart';
import 'dashboard_screen.dart';

class LoginScreen extends StatefulWidget {
  final RainMakerApi api;
  const LoginScreen({super.key, required this.api});

  @override
  State<LoginScreen> createState() => _LoginScreenState();
}

class _LoginScreenState extends State<LoginScreen> {
  final _user = TextEditingController();
  final _pass = TextEditingController();
  bool _busy = false;
  bool _hide = true;
  String? _error;

  @override
  void dispose() {
    _user.dispose();
    _pass.dispose();
    super.dispose();
  }

  Future<void> _login() async {
    setState(() {
      _busy = true;
      _error = null;
    });
    try {
      await widget.api.login(_user.text.trim(), _pass.text);
      if (!mounted) return;
      Navigator.of(context).pushReplacement(
        MaterialPageRoute(builder: (_) => DashboardScreen(api: widget.api)),
      );
    } catch (e) {
      setState(() => _error = e.toString());
    } finally {
      if (mounted) setState(() => _busy = false);
    }
  }

  @override
  Widget build(BuildContext context) {
    final cs = Theme.of(context).colorScheme;
    final tt = Theme.of(context).textTheme;
    return Scaffold(
      body: SafeArea(
        child: Center(
          child: SingleChildScrollView(
            padding: const EdgeInsets.all(24),
            child: ConstrainedBox(
              constraints: const BoxConstraints(maxWidth: 420),
              child: AutofillGroup(
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.stretch,
                  children: [
                    Icon(Icons.sensors, size: 64, color: cs.primary),
                    const SizedBox(height: 12),
                    Text('SmartRoom Guardian', textAlign: TextAlign.center, style: tt.headlineSmall),
                    const SizedBox(height: 4),
                    Text('Sign in with your ESP RainMaker account', textAlign: TextAlign.center, style: tt.bodyMedium),
                    const SizedBox(height: 28),
                    TextField(
                      controller: _user,
                      keyboardType: TextInputType.emailAddress,
                      autofillHints: const [AutofillHints.email],
                      decoration: const InputDecoration(
                          labelText: 'Email', prefixIcon: Icon(Icons.email_outlined), border: OutlineInputBorder()),
                    ),
                    const SizedBox(height: 14),
                    TextField(
                      controller: _pass,
                      obscureText: _hide,
                      autofillHints: const [AutofillHints.password],
                      onSubmitted: (_) {
                        if (!_busy) _login();
                      },
                      decoration: InputDecoration(
                        labelText: 'Password',
                        prefixIcon: const Icon(Icons.lock_outline),
                        border: const OutlineInputBorder(),
                        suffixIcon: IconButton(
                          icon: Icon(_hide ? Icons.visibility : Icons.visibility_off),
                          onPressed: () => setState(() => _hide = !_hide),
                        ),
                      ),
                    ),
                    const SizedBox(height: 20),
                    FilledButton.icon(
                      onPressed: _busy ? null : _login,
                      icon: _busy
                          ? const SizedBox(width: 18, height: 18, child: CircularProgressIndicator(strokeWidth: 2))
                          : const Icon(Icons.login),
                      label: const Text('Sign in'),
                    ),
                    if (_error != null) ...[
                      const SizedBox(height: 14),
                      Text(_error!, style: TextStyle(color: cs.error), textAlign: TextAlign.center),
                    ],
                    const SizedBox(height: 24),
                    Text(
                      'Device → cloud: MQTT over TLS\nCloud → app: HTTPS REST (api.rainmaker.espressif.com)',
                      textAlign: TextAlign.center,
                      style: tt.bodySmall,
                    ),
                  ],
                ),
              ),
            ),
          ),
        ),
      ),
    );
  }
}
'@
[IO.File]::WriteAllText((Join-Path $root 'lib\screens\login_screen.dart'), $c + "`n", $utf8)
Write-Host 'wrote lib/screens/login_screen.dart'

# ---- lib/screens/dashboard_screen.dart
$c = @'
// dashboard_screen.dart - live monitoring, control, thresholds and alerts
import 'dart:async';

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../models/node_state.dart';
import '../services/rainmaker_api.dart';
import '../widgets/metric_tile.dart';
import '../widgets/sparkline.dart';
import 'login_screen.dart';

class DashboardScreen extends StatefulWidget {
  final RainMakerApi api;
  const DashboardScreen({super.key, required this.api});

  @override
  State<DashboardScreen> createState() => _DashboardScreenState();
}

class _DashboardScreenState extends State<DashboardScreen> with WidgetsBindingObserver {
  static const _pollEvery = Duration(seconds: 5);
  static const _statusEvery = 3; // online check every 3rd poll (15 s)
  static const _maxPoints = 120; // 10 minutes at 5 s

  NodeInfo? _node;
  List<NodeInfo> _nodes = [];
  NodeState _s = const NodeState();
  bool _online = false;
  bool _loading = true;
  bool _polling = false;
  String? _error;
  DateTime? _updated;
  Timer? _timer;
  int _pollCount = 0;
  int? _lastAlertCount;
  Duration? _lastCmdLatency;

  final List<double> _tHist = [], _hHist = [], _lHist = [];

  // slider drafts so values do not jump while dragging
  double? _briDraft, _spdDraft, _thTempDraft, _thHumDraft, _thDarkDraft, _thFanDraft, _intDraft;

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
    _bootstrap();
  }

  @override
  void dispose() {
    WidgetsBinding.instance.removeObserver(this);
    _timer?.cancel();
    super.dispose();
  }

  @override
  void didChangeAppLifecycleState(AppLifecycleState state) {
    if (state == AppLifecycleState.resumed) {
      _poll();
      _startPolling();
    } else if (state == AppLifecycleState.paused) {
      _timer?.cancel();
    }
  }

  // ------------------------------------------------------------------
  // data
  // ------------------------------------------------------------------
  Future<void> _bootstrap() async {
    try {
      final nodes = await widget.api.listNodes();
      if (nodes.isEmpty) {
        setState(() {
          _loading = false;
          _error = 'No nodes linked to this account. Set up the board with the RainMaker app first.';
        });
        return;
      }
      final remembered = await widget.api.rememberedNode();
      final pick = nodes.firstWhere((n) => n.id == remembered,
          orElse: () => nodes.firstWhere((n) => n.type == 'Environment Monitor', orElse: () => nodes.first));
      setState(() {
        _nodes = nodes;
        _node = pick;
        _online = pick.online;
        _apply(pick.params);
        _loading = false;
      });
      await widget.api.rememberNode(pick.id);
      _startPolling();
    } catch (e) {
      setState(() {
        _loading = false;
        _error = e.toString();
      });
    }
  }

  void _startPolling() {
    _timer?.cancel();
    _timer = Timer.periodic(_pollEvery, (_) => _poll());
  }

  Future<void> _poll() async {
    final n = _node;
    if (n == null || _polling) return;
    _polling = true;
    try {
      final p = await widget.api.getParams(n.id);
      bool online = _online;
      if (_pollCount++ % _statusEvery == 0) {
        online = await widget.api.isOnline(n.id);
      }
      if (!mounted) return;
      setState(() {
        _online = online;
        _error = null;
        _apply(p);
      });
    } catch (e) {
      if (mounted) setState(() => _error = e.toString());
    } finally {
      _polling = false;
    }
  }

  void _apply(Map<String, dynamic> params) {
    final s = NodeState.fromParams(params);
    _s = s;
    _updated = DateTime.now();
    void push(List<double> l, double v) {
      l.add(v);
      if (l.length > _maxPoints) l.removeAt(0);
    }

    push(_tHist, s.temperature);
    push(_hHist, s.humidity);
    push(_lHist, s.light.toDouble());

    // new alert raised by the device -> in-app notification
    if (_lastAlertCount != null && s.alertCount > _lastAlertCount! && s.alert != 'None') {
      WidgetsBinding.instance.addPostFrameCallback((_) => _showAlert(s.alert));
    }
    _lastAlertCount = s.alertCount;
  }

  void _showAlert(String msg) {
    if (!mounted) return;
    HapticFeedback.heavyImpact();
    SystemSound.play(SystemSoundType.alert);
    ScaffoldMessenger.of(context).showSnackBar(SnackBar(
      backgroundColor: Colors.deepOrange,
      duration: const Duration(seconds: 6),
      content: Row(children: [
        const Icon(Icons.warning_amber_rounded, color: Colors.white),
        const SizedBox(width: 10),
        Expanded(child: Text(msg, style: const TextStyle(color: Colors.white, fontWeight: FontWeight.bold))),
      ]),
    ));
  }

  Future<void> _set(String device, String param, dynamic value) async {
    final n = _node;
    if (n == null) return;
    try {
      await widget.api.setParams(n.id, {
        device: {param: value}
      });
      _lastCmdLatency = widget.api.lastLatency;
      await Future.delayed(const Duration(milliseconds: 700));
      await _poll();
    } catch (e) {
      if (!mounted) return;
      ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text('Command failed: $e')));
    }
  }

  Future<void> _logout() async {
    _timer?.cancel();
    await widget.api.logout();
    if (!mounted) return;
    Navigator.of(context).pushReplacement(MaterialPageRoute(builder: (_) => LoginScreen(api: widget.api)));
  }

  // ------------------------------------------------------------------
  // UI
  // ------------------------------------------------------------------
  @override
  Widget build(BuildContext context) {
    final cs = Theme.of(context).colorScheme;
    return Scaffold(
      appBar: AppBar(
        title: Text(_node?.name ?? 'SmartRoom Guardian'),
        actions: [
          Padding(
            padding: const EdgeInsets.symmetric(horizontal: 4),
            child: Chip(
              avatar: Icon(Icons.circle, size: 12, color: _online ? Colors.green : Colors.red),
              label: Text(_online ? 'Online' : 'Offline'),
              visualDensity: VisualDensity.compact,
            ),
          ),
          if (_nodes.length > 1)
            PopupMenuButton<String>(
              icon: const Icon(Icons.devices),
              onSelected: (id) async {
                final pick = _nodes.firstWhere((x) => x.id == id);
                await widget.api.rememberNode(id);
                setState(() {
                  _node = pick;
                  _tHist.clear();
                  _hHist.clear();
                  _lHist.clear();
                  _lastAlertCount = null;
                });
                _poll();
              },
              itemBuilder: (_) => _nodes
                  .map((x) => PopupMenuItem(
                      value: x.id,
                      child: Text('${x.name} (${x.id.length > 6 ? x.id.substring(0, 6) : x.id})')))
                  .toList(),
            ),
          IconButton(icon: const Icon(Icons.refresh), onPressed: _poll),
          IconButton(icon: const Icon(Icons.logout), onPressed: _logout),
        ],
      ),
      body: _loading
          ? const Center(child: CircularProgressIndicator())
          : RefreshIndicator(
              onRefresh: _poll,
              child: ListView(
                padding: const EdgeInsets.all(12),
                children: [
                  if (_error != null)
                    Card(
                      color: cs.errorContainer,
                      child: ListTile(leading: const Icon(Icons.error_outline), title: Text(_error!)),
                    ),
                  if (_s.alert != 'None' && _s.alert.isNotEmpty)
                    Card(
                      color: Colors.orange.shade100,
                      child: ListTile(
                        leading: const Icon(Icons.warning_amber_rounded, color: Colors.deepOrange),
                        title: Text(_s.alert,
                            style: const TextStyle(fontWeight: FontWeight.bold, color: Colors.black87)),
                        subtitle: Text('Alerts raised since boot: ${_s.alertCount}',
                            style: const TextStyle(color: Colors.black54)),
                      ),
                    ),
                  _metrics(),
                  const SizedBox(height: 4),
                  Sparkline(
                      values: _tHist, color: Colors.deepOrange, label: 'Temperature', unit: '°C', threshold: _s.tempHigh),
                  Sparkline(
                      values: _hHist, color: Colors.blue, label: 'Humidity', unit: '%', threshold: _s.humHigh.toDouble()),
                  Sparkline(
                      values: _lHist,
                      color: Colors.amber.shade700,
                      label: 'Light',
                      unit: '%',
                      threshold: _s.darkLevel.toDouble()),
                  _controls(),
                  _thresholds(),
                  _system(),
                  const SizedBox(height: 24),
                ],
              ),
            ),
    );
  }

  Widget _metrics() {
    return GridView.count(
      crossAxisCount: 3,
      shrinkWrap: true,
      physics: const NeverScrollableScrollPhysics(),
      childAspectRatio: 1.0,
      children: [
        MetricTile(
            icon: Icons.thermostat,
            label: 'Temp',
            value: '${_s.temperature.toStringAsFixed(1)}°',
            color: Colors.deepOrange,
            sub: 'HI ${_s.heatIndex.toStringAsFixed(1)}°C'),
        MetricTile(
            icon: Icons.water_drop,
            label: 'Humidity',
            value: '${_s.humidity.toStringAsFixed(0)}%',
            color: Colors.blue,
            sub: _s.comfort),
        MetricTile(
            icon: Icons.light_mode,
            label: 'Light',
            value: '${_s.light}%',
            color: Colors.amber.shade700,
            sub: '~${_s.lux} lux • ${_s.daylight}'),
      ],
    );
  }

  Widget _controls() {
    return Card(
      child: Padding(
        padding: const EdgeInsets.symmetric(vertical: 8),
        child: Column(children: [
          const ListTile(title: Text('Controls', style: TextStyle(fontWeight: FontWeight.bold)), dense: true),
          SwitchListTile(
            secondary: Icon(Icons.lightbulb, color: _s.lampOn ? Colors.amber : null),
            title: const Text('Lamp'),
            subtitle: Text(_s.lampAuto ? 'Auto (follows daylight)' : 'Manual'),
            value: _s.lampOn,
            onChanged: (v) => _set(Dev.lamp, 'Power', v),
          ),
          _slider('Brightness', _briDraft ?? _s.lampBrightness.toDouble(), 0, 100, 100, '%',
              (v) => setState(() => _briDraft = v), (v) {
            _briDraft = null;
            _set(Dev.lamp, 'Brightness', v.round());
          }),
          SwitchListTile(
            dense: true,
            title: const Text('Lamp auto mode'),
            value: _s.lampAuto,
            onChanged: (v) => _set(Dev.lamp, 'Auto', v),
          ),
          const Divider(),
          SwitchListTile(
            secondary: Icon(Icons.air, color: _s.fanOn ? Colors.teal : null),
            title: const Text('Fan'),
            subtitle: Text(_s.fanAuto ? 'Auto (follows temperature)' : 'Manual'),
            value: _s.fanOn,
            onChanged: (v) => _set(Dev.fan, 'Power', v),
          ),
          _slider('Speed', _spdDraft ?? _s.fanSpeed.toDouble(), 0, 5, 5, '', (v) => setState(() => _spdDraft = v),
              (v) {
            _spdDraft = null;
            _set(Dev.fan, 'Speed', v.round());
          }),
          SwitchListTile(
            dense: true,
            title: const Text('Fan auto mode'),
            value: _s.fanAuto,
            onChanged: (v) => _set(Dev.fan, 'Auto', v),
          ),
          const Divider(),
          SwitchListTile(
            secondary: Icon(Icons.notifications_active, color: _s.alarmArmed ? Colors.red : null),
            title: const Text('Alarm buzzer armed'),
            value: _s.alarmArmed,
            onChanged: (v) => _set(Dev.alarm, 'Power', v),
          ),
        ]),
      ),
    );
  }

  Widget _thresholds() {
    return Card(
      child: Padding(
        padding: const EdgeInsets.symmetric(vertical: 8),
        child: Column(children: [
          const ListTile(
              title: Text('Thresholds & settings', style: TextStyle(fontWeight: FontWeight.bold)), dense: true),
          _slider('Temp high', _thTempDraft ?? _s.tempHigh, 25, 50, 50, '°C',
              (v) => setState(() => _thTempDraft = v), (v) {
            _thTempDraft = null;
            _set(Dev.mon, 'Temp High', double.parse(v.toStringAsFixed(1)));
          }, decimals: 1),
          _slider('Humidity high', _thHumDraft ?? _s.humHigh.toDouble(), 40, 95, 55, '%',
              (v) => setState(() => _thHumDraft = v), (v) {
            _thHumDraft = null;
            _set(Dev.mon, 'Humidity High', v.round());
          }),
          _slider('Dark level', _thDarkDraft ?? _s.darkLevel.toDouble(), 5, 80, 75, '%',
              (v) => setState(() => _thDarkDraft = v), (v) {
            _thDarkDraft = null;
            _set(Dev.mon, 'Dark Level', v.round());
          }),
          _slider('Fan on temp', _thFanDraft ?? _s.fanOnTemp, 24, 45, 42, '°C',
              (v) => setState(() => _thFanDraft = v), (v) {
            _thFanDraft = null;
            _set(Dev.mon, 'Fan On Temp', double.parse(v.toStringAsFixed(1)));
          }, decimals: 1),
          _slider('Sample interval', _intDraft ?? _s.interval.toDouble(), 2, 60, 58, 's',
              (v) => setState(() => _intDraft = v), (v) {
            _intDraft = null;
            _set(Dev.mon, 'Interval', v.round());
          }),
        ]),
      ),
    );
  }

  Widget _system() {
    final t = Theme.of(context).textTheme;
    Widget row(String k, String v) => Padding(
          padding: const EdgeInsets.symmetric(vertical: 2),
          child: Row(children: [
            Expanded(child: Text(k, style: t.bodyMedium)),
            Flexible(child: Text(v, style: t.bodyMedium, textAlign: TextAlign.right, overflow: TextOverflow.ellipsis)),
          ]),
        );
    return Card(
      child: Padding(
        padding: const EdgeInsets.all(16),
        child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
          Text('System', style: t.titleSmall?.copyWith(fontWeight: FontWeight.bold)),
          const SizedBox(height: 8),
          row('Node ID', _node?.id ?? '-'),
          row('Firmware', _s.firmware.isEmpty ? (_node?.fwVersion ?? '-') : _s.firmware),
          row('Wi-Fi RSSI', '${_s.rssi} dBm'),
          row('Uptime', _s.uptimeText),
          row('Status', _s.status),
          row('Last update', _updated == null ? '-' : TimeOfDay.fromDateTime(_updated!).format(context)),
          row('Last REST round trip', '${widget.api.lastLatency.inMilliseconds} ms'),
          row('Last command (app → cloud)',
              _lastCmdLatency == null ? '-' : '${_lastCmdLatency!.inMilliseconds} ms'),
        ]),
      ),
    );
  }

  Widget _slider(String label, double value, double min, double max, int divisions, String unit,
      ValueChanged<double> onChanged, ValueChanged<double> onEnd,
      {int decimals = 0}) {
    final v = value.clamp(min, max).toDouble();
    return Padding(
      padding: const EdgeInsets.symmetric(horizontal: 16),
      child: Row(children: [
        SizedBox(width: 110, child: Text(label)),
        Expanded(
          child: Slider(
            value: v,
            min: min,
            max: max,
            divisions: divisions,
            label: '${v.toStringAsFixed(decimals)}$unit',
            onChanged: onChanged,
            onChangeEnd: onEnd,
          ),
        ),
        SizedBox(width: 56, child: Text('${v.toStringAsFixed(decimals)}$unit', textAlign: TextAlign.right)),
      ]),
    );
  }
}
'@
[IO.File]::WriteAllText((Join-Path $root 'lib\screens\dashboard_screen.dart'), $c + "`n", $utf8)
Write-Host 'wrote lib/screens/dashboard_screen.dart'

# ---- lib/widgets/metric_tile.dart
$c = @'
// metric_tile.dart - compact value tile
import 'package:flutter/material.dart';

class MetricTile extends StatelessWidget {
  final IconData icon;
  final String label;
  final String value;
  final Color color;
  final String? sub;

  const MetricTile({
    super.key,
    required this.icon,
    required this.label,
    required this.value,
    required this.color,
    this.sub,
  });

  @override
  Widget build(BuildContext context) {
    final t = Theme.of(context).textTheme;
    return Card(
      child: Padding(
        padding: const EdgeInsets.all(12),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Row(children: [
              Icon(icon, color: color, size: 20),
              const SizedBox(width: 6),
              Flexible(child: Text(label, style: t.labelMedium, overflow: TextOverflow.ellipsis)),
            ]),
            const SizedBox(height: 6),
            FittedBox(
              fit: BoxFit.scaleDown,
              alignment: Alignment.centerLeft,
              child: Text(value, style: t.headlineSmall?.copyWith(fontWeight: FontWeight.w600)),
            ),
            if (sub != null) Text(sub!, style: t.bodySmall, overflow: TextOverflow.ellipsis),
          ],
        ),
      ),
    );
  }
}
'@
[IO.File]::WriteAllText((Join-Path $root 'lib\widgets\metric_tile.dart'), $c + "`n", $utf8)
Write-Host 'wrote lib/widgets/metric_tile.dart'

# ---- lib/widgets/sparkline.dart
$c = @'
// sparkline.dart - lightweight trend chart (no third-party chart package)
import 'dart:math' as math;

import 'package:flutter/material.dart';

class Sparkline extends StatelessWidget {
  final List<double> values;
  final Color color;
  final String label;
  final String unit;
  final double? threshold;

  const Sparkline({
    super.key,
    required this.values,
    required this.color,
    required this.label,
    required this.unit,
    this.threshold,
  });

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final last = values.isEmpty ? null : values.last;
    final lo = values.isEmpty ? 0.0 : values.reduce(math.min);
    final hi = values.isEmpty ? 0.0 : values.reduce(math.max);
    return Card(
      child: Padding(
        padding: const EdgeInsets.fromLTRB(12, 10, 12, 10),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Row(children: [
              Text(label, style: theme.textTheme.titleSmall),
              const Spacer(),
              Text(last == null ? '--' : '${last.toStringAsFixed(1)} $unit',
                  style: theme.textTheme.titleSmall?.copyWith(color: color, fontWeight: FontWeight.bold)),
            ]),
            const SizedBox(height: 6),
            SizedBox(
              height: 70,
              width: double.infinity,
              child: CustomPaint(painter: _SparkPainter(values, color, threshold, theme.colorScheme.outlineVariant)),
            ),
            const SizedBox(height: 4),
            Text(
              values.isEmpty
                  ? 'Waiting for data...'
                  : 'min ${lo.toStringAsFixed(1)}  max ${hi.toStringAsFixed(1)}  (${values.length} pts)',
              style: theme.textTheme.bodySmall,
            ),
          ],
        ),
      ),
    );
  }
}

class _SparkPainter extends CustomPainter {
  final List<double> v;
  final Color color;
  final double? threshold;
  final Color grid;

  _SparkPainter(this.v, this.color, this.threshold, this.grid);

  @override
  void paint(Canvas canvas, Size size) {
    final gridPaint = Paint()
      ..color = grid
      ..strokeWidth = 1;
    for (int i = 0; i <= 2; i++) {
      final y = size.height * i / 2;
      canvas.drawLine(Offset(0, y), Offset(size.width, y), gridPaint);
    }
    if (v.length < 2) return;

    double lo = v.reduce(math.min), hi = v.reduce(math.max);
    if (threshold != null) {
      lo = math.min(lo, threshold!);
      hi = math.max(hi, threshold!);
    }
    if ((hi - lo).abs() < 1e-6) {
      hi += 1;
      lo -= 1;
    }
    double yOf(double x) => size.height - (x - lo) / (hi - lo) * size.height;

    final path = Path();
    for (int i = 0; i < v.length; i++) {
      final x = size.width * i / (v.length - 1);
      if (i == 0) {
        path.moveTo(x, yOf(v[i]));
      } else {
        path.lineTo(x, yOf(v[i]));
      }
    }
    final fill = Path.from(path)
      ..lineTo(size.width, size.height)
      ..lineTo(0, size.height)
      ..close();
    canvas.drawPath(fill, Paint()..color = color.withValues(alpha: 0.12));
    canvas.drawPath(
        path,
        Paint()
          ..color = color
          ..strokeWidth = 2
          ..style = PaintingStyle.stroke);

    if (threshold != null) {
      final ty = yOf(threshold!);
      final dash = Paint()
        ..color = Colors.redAccent
        ..strokeWidth = 1.2;
      for (double x = 0; x < size.width; x += 8) {
        canvas.drawLine(Offset(x, ty), Offset(math.min(x + 4, size.width), ty), dash);
      }
    }
  }

  @override
  bool shouldRepaint(covariant _SparkPainter old) => true;
}
'@
[IO.File]::WriteAllText((Join-Path $root 'lib\widgets\sparkline.dart'), $c + "`n", $utf8)
Write-Host 'wrote lib/widgets/sparkline.dart'

Write-Host ''
Write-Host 'Done. Now run: flutter clean ; flutter pub get ; flutter run'
