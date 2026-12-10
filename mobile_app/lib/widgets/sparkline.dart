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
