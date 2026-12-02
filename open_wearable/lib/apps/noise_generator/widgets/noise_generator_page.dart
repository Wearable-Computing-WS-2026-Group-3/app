import 'dart:async';
import 'dart:typed_data';

import 'package:audioplayers/audioplayers.dart';
import 'package:flutter/material.dart';
import 'package:flutter_platform_widgets/flutter_platform_widgets.dart';
import 'package:open_wearable/apps/noise_generator/model/signal_generator.dart';
import 'package:open_wearable/widgets/sensors/sensor_page_spacing.dart';

/// Plays 10-second synthesized white noise or a linear chirp.
class NoiseGeneratorPage extends StatefulWidget {
  const NoiseGeneratorPage({super.key});

  @override
  State<NoiseGeneratorPage> createState() => _NoiseGeneratorPageState();
}

class _NoiseGeneratorPageState extends State<NoiseGeneratorPage> {
  final AudioPlayer _player = AudioPlayer();

  @override
  void dispose() {
    unawaited(_player.dispose());
    super.dispose();
  }

  Future<void> _play(Uint8List wavBytes) async {
    await _player.stop();
    await _player.play(BytesSource(wavBytes, mimeType: 'audio/wav'));
  }

  @override
  Widget build(BuildContext context) {
    return PlatformScaffold(
      appBar: PlatformAppBar(
        title: PlatformText('Noise & Chirp Generator'),
      ),
      body: ListView(
        padding: SensorPageSpacing.pagePaddingWithBottomInset(context),
        children: [
          PlatformElevatedButton(
            onPressed: () => _play(generateWhiteNoiseWav()),
            child: PlatformText('Play White Noise'),
          ),
          const SizedBox(height: 12),
          PlatformElevatedButton(
            onPressed: () => _play(generateChirpWav()),
            child: PlatformText('Play Chirp'),
          ),
          const SizedBox(height: 12),
          PlatformElevatedButton(
            onPressed: _player.stop,
            child: PlatformText('Stop'),
          ),
        ],
      ),
    );
  }
}
