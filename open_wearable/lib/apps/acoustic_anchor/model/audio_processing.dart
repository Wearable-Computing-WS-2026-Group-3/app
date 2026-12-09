// ---------------------------------------------------------------------------
// Dart-Seite des räumlichen Audios (FFI-Anbindung an libspatial_audio.so).
//
// Ort: lib/apps/acoustic_anchor/model/audio_processing.dart
//
// WIE DAS ZUSAMMENSPIELT
//   Dart schickt nur Zahlen (Winkel, Distanz). Die gesamte Audioverarbeitung (Steam Audio,
//   Oboe) läuft nativ auf einem eigenen Echtzeit-Thread. Dart wird dadurch nie Teil des
//   Audio-Pfads, ruckelnde UI stört den Klang nicht.
//
//   Dart  --FFI-->  sa_set_position()  --atomic-->  Audio-Thread  -->  Kopfhörer
//
// BENUTZUNG
//   final audio = AudioProcessing.instance;
//   audio.start();                         // Testsignal: Rauschimpulse
//   audio.setPosition(angleDeg: 30, distanceM: 1.5);   // bei jedem Sensor-Update
//   audio.stop();
//
// KOORDINATEN
//   Winkel in Grad, 0 = geradeaus, +90 = rechts, -90 = links, 180 = hinten.
//   Zählt euer Sensor anders (z. B. im Uhrzeigersinn von oben), rechne vorher um.
// ---------------------------------------------------------------------------
import 'dart:ffi';
import 'dart:io' show Platform;
import 'dart:typed_data';

import 'package:ffi/ffi.dart'; // calloc: nativer Speicher, den der GC nicht verschiebt

// --- Signaturen ------------------------------------------------------------
// Jede C-Funktion braucht ZWEI Typbeschreibungen: wie sie in C aussieht (Int32, Float)
// und wie Dart sie sieht (int, double). dart:ffi übersetzt dazwischen.
// Die Namen unten müssen exakt zu spatial_audio.h passen.
typedef _StartC = Int32 Function(Pointer<Float> samples, Int32 count);
typedef _StartDart = int Function(Pointer<Float> samples, int count);
typedef _SetPositionC = Void Function(Float azimuthDeg, Float distanceM);
typedef _SetPositionDart = void Function(double azimuthDeg, double distanceM);
typedef _StopC = Void Function();
typedef _StopDart = void Function();

class AudioProcessing {
  AudioProcessing._();

  static final AudioProcessing instance = AudioProcessing._();

  late final _StartDart _start;
  late final _SetPositionDart _setPosition;
  late final _StopDart _stop;
  bool _loaded = false;

  bool _running = false;
  double _azimuthDeg = 0;
  double _distanceM = 1;

  bool get isRunning => _running;

  void _load() {
    if (_loaded) return;
    if (!Platform.isAndroid) {
      throw UnsupportedError('AudioProcessing ist nur auf Android verfügbar.');
    }
    // Gradle packt libspatial_audio.so (aus CMake) ins APK, Android findet sie per Namen.
    final lib = DynamicLibrary.open('libspatial_audio.so');
    _start = lib.lookupFunction<_StartC, _StartDart>('sa_start');
    // isLeaf: schneller Aufruf ohne Übergabe-Overhead. Erlaubt, weil die C-Funktion kurz ist
    // und nie zurück in Dart ruft. Wichtig bei vielen Aufrufen pro Sekunde (Head-Tracking).
    _setPosition = lib.lookupFunction<_SetPositionC, _SetPositionDart>(
      'sa_set_position',
      isLeaf: true,
    );
    _stop = lib.lookupFunction<_StopC, _StopDart>('sa_stop');
    _loaded = true;
  }

  /// Startet die Ausgabe. Ohne [mono] läuft ein eingebautes Testsignal (Rauschimpulse,
  /// gut zu orten). [mono] = Mono-Samples (-1..1) mit 48 kHz, wird in Schleife abgespielt.
  /// Wirft [StateError], wenn der Start scheitert.
  void start([Float32List? mono]) {
    _load();
    int result;
    if (mono == null) {
      result = _start(nullptr, 0);
    } else {
      // Dart-Speicher darf nicht direkt an C gehen (der GC kann ihn verschieben). Darum:
      // nativen Speicher reservieren, kopieren, übergeben, freigeben. C kopiert selbst weiter.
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
    // Zuletzt gemerkte Position sofort anwenden (falls vor dem Start schon gesetzt).
    _setPosition(_azimuthDeg, _distanceM);
  }

  /// Setzt die Position der Quelle relativ zum Kopf. Beliebig oft aufrufbar.
  /// Ungültige Werte (NaN, unendlich) werden ignoriert, damit ein fehlerhafter Sensorwert
  /// nicht den Audio-Thread vergiftet.
  void setPosition({required double angleDeg, required double distanceM}) {
    if (!angleDeg.isFinite || !distanceM.isFinite) return;
    // Auf -180..180 bringen. Dart-% liefert bei positivem Teiler nie negative Werte.
    _azimuthDeg = (angleDeg + 180) % 360 - 180;
    _distanceM = distanceM < 0.1 ? 0.1 : distanceM;
    if (_running) _setPosition(_azimuthDeg, _distanceM);
  }

  /// Stoppt die Ausgabe und gibt den nativen Audio-Stream frei.
  void stop() {
    if (!_loaded) return;
    _stop();
    _running = false;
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
