import 'dart:math';
import 'dart:typed_data';
import 'wav_encoder.dart';

const int _sampleRate = 48000;
const int _durationSeconds = 10;
const int _numSamples = _sampleRate * _durationSeconds;
const int _amplitude = 16000;

Uint8List generateWhiteNoiseWav() {
  final random = Random(42);
  final samples = Int16List(_numSamples);
  for (var i = 0; i < _numSamples; i++) {
    samples[i] = ((random.nextDouble() * 2 - 1) * _amplitude).round();
  }
  return buildWavBytes(
    pcmBytes: samples.buffer.asUint8List(), 
    sampleRate: _sampleRate, 
    numChannels: 1,
  );
}

/// 100 ms chirp - 400 ms silent
Uint8List generateChirpWav() {
  const f0 = 1000.0;
  const f1 = 7500.0;
  const chirpDuration = 0.1;
  const period = 0.5;
  const k = (f1 - f0) / chirpDuration;

  final chirpSamples = (_sampleRate * chirpDuration).round();
  final periodSamples = (_sampleRate * period).round();
  final samples = Int16List(_numSamples);

  for (var i = 0; i < _numSamples; i++) {
    final posInPeriod = i % periodSamples;
    if (posInPeriod < chirpSamples) {
      final t = posInPeriod / _sampleRate;
      final phase = 2 * pi * (f0 * t + 0.5 * k * t * t);
      samples[i] = (sin(phase) * _amplitude).round();
    }
  }
  return buildWavBytes(
    pcmBytes: samples.buffer.asUint8List(), 
    sampleRate: _sampleRate, 
    numChannels: 1,
  );
}
