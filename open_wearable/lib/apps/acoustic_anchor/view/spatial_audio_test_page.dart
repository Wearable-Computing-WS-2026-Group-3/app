import 'dart:async';

import 'package:flutter/material.dart';

import 'package:open_wearable/apps/acoustic_anchor/model/audio_processing.dart';

/// Debug page: plays the built-in test signal live at fixed angles. No files are created.
///
/// - Tap an angle to hear the source at that position (starts the audio on first tap).
/// - "Play all in sequence" plays every angle for a few seconds, one after another.
/// - The distance slider changes the distance of the currently selected position.
class SpatialAudioTestPage extends StatefulWidget {
  const SpatialAudioTestPage({super.key});

  @override
  State<SpatialAudioTestPage> createState() => _SpatialAudioTestPageState();
}

class _SpatialAudioTestPageState extends State<SpatialAudioTestPage> {
  static const _angles = [0, 45, -45, 90, -90, 135, -135, 180];
  static const _segmentDuration = Duration(seconds: 3);

  final _audio = AudioProcessing.instance;
  int? _selected;
  double _distance = 1.0;
  bool _sequenceRunning = false;

  // Identifies the currently valid sequence run. Incrementing it cancels older runs,
  // so two loops can never play at the same time.
  int _runId = 0;

  @override
  void dispose() {
    _runId++;
    _audio.stop();
    super.dispose();
  }

  String _label(int angle) => angle > 0 ? '+$angle°' : '$angle°';

  /// Starts the audio engine if needed. Returns false if starting failed.
  bool _ensureStarted() {
    if (_audio.isRunning) return true;
    try {
      _audio.start();
      return true;
    } on StateError catch (e) {
      if (mounted) {
        ScaffoldMessenger.of(context)
            .showSnackBar(SnackBar(content: Text(e.message)));
      }
      return false;
    }
  }

  void play(int angle, double distance) {
    if (!_ensureStarted()) return;
    _audio.setPosition(angleDeg: angle.toDouble(), distanceM: distance);
    setState(() => _selected = angle);
  }

  Future<void> _toggleSequence() async {
    if (_sequenceRunning) {
      _runId++; // cancels the running loop
      setState(() => _sequenceRunning = false);
      return;
    }
    if (!_ensureStarted()) return;
    final id = ++_runId;
    setState(() => _sequenceRunning = true);
    for (final angle in _angles) {
      if (id != _runId || !mounted) return;
      play(angle, _distance);
      await Future.delayed(_segmentDuration);
    }
    if (id == _runId && mounted) setState(() => _sequenceRunning = false);
  }

  void _stopAll() {
    _runId++;
    _audio.stop();
    setState(() {
      _selected = null;
      _sequenceRunning = false;
    });
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      appBar: AppBar(title: const Text('Spatial audio test')),
      body: Padding(
        padding: const EdgeInsets.all(16),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            const Text('Put on headphones and start quietly.\n'
                '0° = front, + = right, − = left, 180° = behind.'),
            const SizedBox(height: 16),
            Wrap(
              spacing: 8,
              children: [
                for (final a in _angles)
                  ChoiceChip(
                    label: Text(_label(a)),
                    selected: _selected == a,
                    onSelected: (_) {
                      _runId++; // a manual tap cancels a running sequence
                      setState(() => _sequenceRunning = false);
                      play(a, _distance);
                    },
                  ),
              ],
            ),
            const SizedBox(height: 16),
            Text('Distance: ${_distance.toStringAsFixed(1)} m'),
            Slider(
              min: 0.3,
              max: 6,
              value: _distance,
              onChanged: (v) {
                setState(() => _distance = v);
                if (_selected != null) play(_selected!, _distance);
              },
            ),
            const SizedBox(height: 8),
            Row(
              children: [
                FilledButton(
                  onPressed: _toggleSequence,
                  child: Text(
                      _sequenceRunning ? 'Cancel sequence' : 'Play all in sequence'),
                ),
                const SizedBox(width: 12),
                OutlinedButton(
                  onPressed: _audio.isRunning ? _stopAll : null,
                  child: const Text('Stop'),
                ),
              ],
            ),
          ],
        ),
      ),
    );
  }
}
