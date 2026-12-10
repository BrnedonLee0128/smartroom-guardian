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
                      values: _tHist, color: Colors.deepOrange, label: 'Temperature', unit: 'Â°C', threshold: _s.tempHigh),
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
            value: '${_s.temperature.toStringAsFixed(1)}Â°',
            color: Colors.deepOrange,
            sub: 'HI ${_s.heatIndex.toStringAsFixed(1)}Â°C'),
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
            sub: '~${_s.lux} lux â€¢ ${_s.daylight}'),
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
          _slider('Temp high', _thTempDraft ?? _s.tempHigh, 25, 50, 50, 'Â°C',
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
          _slider('Fan on temp', _thFanDraft ?? _s.fanOnTemp, 24, 45, 42, 'Â°C',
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
          row('Last command (app â†’ cloud)',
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
