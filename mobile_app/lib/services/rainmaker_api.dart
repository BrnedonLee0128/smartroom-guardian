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
