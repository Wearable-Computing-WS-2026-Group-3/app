import 'dart:ffi';
import 'dart:math';

import 'package:flutter/material.dart';

import 'package:flutter_platform_widgets/flutter_platform_widgets.dart';

class PositionView extends StatefulWidget {
  const PositionView({super.key});

  @override
  State<PositionView> createState() => _PositionViewState();
}

class _PositionViewState extends State<PositionView> {
  Offset? position;

  double achsisTextOffset = 10;

  bool manualPosition = false;

  String _format(double value) =>
      (value.abs() < 0.005 ? 0.0 : value).toStringAsFixed(2);

  double _angle(double x, double y) => atan2(x, y) / pi * 180;

  double _distance(double x, double y) => max(sqrt(x * x + y * y), 0.3);

  @override
  Widget build(BuildContext context) {
    return Column(
      children: [
        Row(
          children: [
            Expanded(
              child: Text(
                "Set Position manually",
              ),
            ),
            PlatformSwitch(
              value: manualPosition,
              onChanged: (newValue) {
                setState(() {
                  manualPosition = newValue;
                });
              },
            ),
          ],
        ),
        Expanded(
          child: LayoutBuilder(
            builder: (context, constraints) {
              final size = constraints.biggest;
              final imageSize = (size.shortestSide * 0.25).clamp(0.0, 100.0);
              final markerSize = (size.shortestSide * 0.1).clamp(0.0, 24.0);
              final axisColor =
                  Theme.of(context).colorScheme.onSurface.withOpacity(0.4);
              final metersPerPixel =
                  size.shortestSide > 0 ? 4.0 / size.shortestSide : 0.0;
              final xExtent = size.width * metersPerPixel / 2;
              final yExtent = size.height * metersPerPixel / 2;
              final labelStyle = Theme.of(context).textTheme.bodySmall;

              return GestureDetector(
                behavior: HitTestBehavior.opaque,
                onTapDown: (details) {
                  setState(() {
                    if (manualPosition) {
                      position = Offset(
                        (details.localPosition.dx - size.width / 2) *
                            metersPerPixel,
                        (size.height / 2 - details.localPosition.dy) *
                            metersPerPixel,
                      );
                    }
                  });
                },
                child: Stack(
                  fit: StackFit.expand,
                  clipBehavior: Clip.none,
                  children: [
                    Center(child: Container(height: 1, color: axisColor)),
                    Center(child: Container(width: 1, color: axisColor)),
                    Center(
                      child: Image.asset(
                        'lib/apps/acoustic_anchor/assets/human_top.png',
                        width: imageSize,
                        height: imageSize,
                        fit: BoxFit.contain,
                      ),
                    ),
                    Align(
                        alignment: Alignment.centerLeft,
                        child: Transform.translate(
                            offset: Offset(0, achsisTextOffset),
                            child: Text('${_format(-xExtent)} m',
                                style: labelStyle))),
                    Align(
                        alignment: Alignment.centerRight,
                        child: Transform.translate(
                            offset: Offset(0, achsisTextOffset),
                            child: Text('${_format(xExtent)} m',
                                style: labelStyle))),
                    Align(
                        alignment: Alignment.topCenter,
                        child: Transform.translate(
                            offset: Offset(-(achsisTextOffset + 15), 0),
                            child: Text('${_format(yExtent)} m',
                                style: labelStyle))),
                    Align(
                        alignment: Alignment.bottomCenter,
                        child: Transform.translate(
                            offset: Offset(-(achsisTextOffset + 15), 0),
                            child: Text('${_format(-yExtent)} m',
                                style: labelStyle))),
                    if (position != null && metersPerPixel > 0)
                      Positioned(
                        left: size.width / 2 +
                            position!.dx / metersPerPixel -
                            markerSize / 2,
                        top: size.height / 2 -
                            position!.dy / metersPerPixel -
                            markerSize / 2,
                        child: IgnorePointer(
                          child: Image.asset(
                            'lib/apps/acoustic_anchor/assets/sound_origin.png',
                            width: markerSize,
                            height: markerSize,
                            fit: BoxFit.contain,
                          ),
                        ),
                      ),
                    if (position != null)
                      Align(
                        alignment: Alignment.bottomLeft,
                        child: Text(
                          'α: ${(_angle(position!.dx, position!.dy)).round()}°, d: ${_format(_distance(position!.dx, position!.dy))} m',
                          style: labelStyle,
                        ),
                      ),
                  ],
                ),
              );
            },
          ),
        ),
      ],
    );
  }
}
