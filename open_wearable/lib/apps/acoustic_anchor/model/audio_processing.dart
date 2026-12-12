// ---------------------------------------------------------------------------
// Dart side of the spatial audio (FFI binding to libspatial_audio.so).
//
// Location: lib/apps/acoustic_anchor/model/audio_processing.dart
//
// HOW IT FITS TOGETHER
//   Dart only sends numbers (angle, distance). All audio processing (Steam Audio,
//   Oboe) runs natively on its own real-time thread. Dart is therefore never part of the
//   audio path, so a janky UI does not disturb the sound.
//
//   Dart  --FFI-->  sa_set_position()  --atomic-->  audio thread  -->  headphones
//
// USAGE
//   final audio = AudioProcessing.instance;
//   audio.start();                         // test signal: noise bursts
//   audio.setPosition(angleDeg: 30, distanceM: 1.5);   // on every sensor update
//   audio.stop();
//
// COORDINATES
//   Angle in degrees, 0 = straight ahead, +90 = right, -90 = left, 180 = behind.
//   If your sensor counts differently (e.g. clockwise seen from above), convert first.
// ---------------------------------------------------------------------------
import 'dart:ffi';
import 'dart:io' show Directory, Platform;
import 'dart:typed_data';

import 'package:ffi/ffi.dart'; // calloc: native memory that the GC does not move

// --- Signatures ------------------------------------------------------------
// Every C function needs TWO type descriptions: how it looks in C (Int32, Float)
// and how Dart sees it (int, double). dart:ffi translates between them.
// The names below must match spatial_audio.h exactly.
typedef _StartC = Int32 Function(Pointer<Float> samples, Int32 count);
typedef _StartDart = int Function(Pointer<Float> samples, int count);
typedef _SetPositionC = Void Function(Float azimuthDeg, Float distanceM);
typedef _SetPositionDart = void Function(double azimuthDeg, double distanceM);
typedef _StopC = Void Function();
typedef _StopDart = void Function();
typedef _RenderWavC = Int32 Function(
    Pointer<Utf8> path, Float azimuthDeg, Float distanceM, Float seconds);
typedef _RenderWavDart = int Function(
    Pointer<Utf8> path, double azimuthDeg, double distanceM, double seconds);

class AudioProcessing {
  AudioProcessing._();

  /// There is exactly one audio stream, hence exactly one instance.
  static final AudioProcessing instance = AudioProcessing._();

  // The library is only loaded on first access (late final), not at app start.
  late final _StartDart _start;
  late final _SetPositionDart _setPosition;
  late final _StopDart _stop;
  late final _RenderWavDart _renderWav;
  bool _loaded = false;

  bool _running = false;
  double _azimuthDeg = 0;
  double _distanceM = 1;

  /// Is the output currently running?
  bool get isRunning => _running;

  void _load() {
    if (_loaded) return;
    if (!Platform.isAndroid) {
      throw UnsupportedError('AudioProcessing ist nur auf Android verfügbar.');
    }
    // Gradle packs libspatial_audio.so (built by CMake) into the APK, Android finds it by name.
    final lib = DynamicLibrary.open('libspatial_audio.so');
    _start = lib.lookupFunction<_StartC, _StartDart>('sa_start');
    // isLeaf: fast call without hand-over overhead. Allowed because the C function is short
    // and never calls back into Dart. Important for many calls per second (head tracking).
    _setPosition = lib.lookupFunction<_SetPositionC, _SetPositionDart>(
      'sa_set_position',
      isLeaf: true,
    );
    _stop = lib.lookupFunction<_StopC, _StopDart>('sa_stop');
    _renderWav = lib.lookupFunction<_RenderWavC, _RenderWavDart>('sa_render_wav');
    _loaded = true;
  }

  /// Starts the output. Without [mono], a built-in test signal plays (noise bursts,
  /// easy to localize). [mono] = mono samples (-1..1) at 48 kHz, played in a loop.
  /// Throws [StateError] if starting fails.
  void start([Float32List? mono]) {
    _load();
    int result;
    if (mono == null) {
      result = _start(nullptr, 0);
    } else {
      // Dart memory must not be passed directly to C (the GC may move it). So:
      // allocate native memory, copy, pass, free. C makes its own copy.
      final ptr = calloc<Float>(mono.length);
      try {
        ptr.asTypedList(mono.length).setAll(0, mono);
        result = _start(ptr, mono.length);
      } finally {
        calloc.free(ptr);
      }
    }
    if (result != 0) {
      throw StateError('Audiostart fehlgeschlagen: ${_describe(result)}');
    }
    _running = true;
    // Apply the last remembered position right away (in case it was set before starting).
    _setPosition(_azimuthDeg, _distanceM);
  }

  /// Sets the position of the source relative to the head. May be called as often as needed.
  /// Invalid values (NaN, infinity) are ignored so that a faulty sensor value
  /// cannot poison the audio thread.
  void setPosition({required double angleDeg, required double distanceM}) {
    if (!angleDeg.isFinite || !distanceM.isFinite) return;
    // Bring into -180..180. Dart's % never returns negative values for a positive divisor.
    _azimuthDeg = (angleDeg + 180) % 360 - 180;
    _distanceM = distanceM < 0.1 ? 0.1 : distanceM;
    if (_running) _setPosition(_azimuthDeg, _distanceM);
  }

  /// Stops the output and releases the native audio stream.
  void stop() {
    if (!_loaded) return;
    _stop();
    _running = false;
  }

  /// Renders the test signal at a fixed position into a WAV file (stereo, 16 bit, 48 kHz),
  /// without audio output. Uses exactly the same renderer (Steam Audio) as the live output.
  /// Throws [StateError] if anything fails.
  void renderToWav({
    required String path,
    required double angleDeg,
    double distanceM = 1.0,
    double seconds = 4.0,
  }) {
    _load();
    final nativePath = path.toNativeUtf8();
    try {
      final result = _renderWav(nativePath, angleDeg, distanceM, seconds);
      if (result != 0) {
        throw StateError('WAV-Export fehlgeschlagen (Code $result): $path');
      }
    } finally {
      calloc.free(nativePath);
    }
  }

  /// Creates one WAV file each for 0°, ±45°, ±90°, ±135° and 180° in [directory].
  /// File names e.g. winkel_000.wav, winkel_+045.wav (right), winkel_-045.wav (left).
  /// Returns the paths of the created files.
  List<String> exportAngleSamples(
    String directory, {
    double distanceM = 1.0,
    double seconds = 4.0,
  }) {
    const angles = [0, 45, -45, 90, -90, 135, -135, 180];
    Directory(directory).createSync(recursive: true);
    final files = <String>[];
    for (final a in angles) {
      final sign = a > 0 ? '+' : (a < 0 ? '-' : '');
      final name = 'winkel_$sign${a.abs().toString().padLeft(3, '0')}.wav';
      final path = '$directory/$name';
      renderToWav(
          path: path,
          angleDeg: a.toDouble(),
          distanceM: distanceM,
          seconds: seconds);
      files.add(path);
    }
    return files;
  }

  String _describe(int code) {
    switch (code) {
      case -1:
        return 'Stream-Builder nicht erstellbar (Code -1)';
      case -2:
        return 'Audiostream konnte nicht geöffnet werden (Code -2)';
      case -3:
        return 'Audiostream konnte nicht gestartet werden (Code -3)';
      case -4:
        return 'Steam Audio konnte nicht initialisiert werden (Code -4)';
      default:
        return 'Unbekannter Fehler (Code $code)';
    }
  }
}