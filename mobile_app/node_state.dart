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
