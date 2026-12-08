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
