// ---------------------------------------------------------------------------
// BinauralRenderer mit Steam Audio (HRTF).
//
// Gleiche Schnittstelle wie die frühere Version (setSource, setPosition, render),
// darum bleiben spatial_audio.cpp und der Dart-Code fast unverändert.
// Neu ist nur init(): Steam Audio muss einmal eingerichtet werden und kann scheitern.
//
// WAS STEAM AUDIO MACHT
//   Statt Laufzeit/Pegel/Tiefpass zu schätzen (alte Version), faltet Steam Audio das
//   Mono-Signal mit gemessenen Ohrimpulsantworten (HRTF) für die gewünschte Richtung.
//   Das ergibt auch Höhen- und Vorne/Hinten-Hinweise, die unser einfaches Modell nicht hatte.
//   NICHT enthalten ist die Entfernung: Steam Audios Binaural-Effekt kennt nur die RICHTUNG.
//   Den Pegelabfall mit der Distanz rechnen wir deshalb selbst (Faktor 1/d).
//
// DIE DREI ARBEITSSCHRITTE
//   1. init()         (Dart-Thread, einmalig):  Context, HRTF, Effekt und Puffer anlegen.
//   2. processFrame() (Audio-Thread, wiederholt): genau kFrameSize Samples verarbeiten.
//   3. shutdown()     (Dart-Thread, am Ende):    alles wieder freigeben.
//
// WARUM EIN BLOCKPUFFER
//   Steam Audio arbeitet immer mit einer festen Blockgröße (kFrameSize), Oboe ruft uns aber
//   mit wechselnden Größen auf (z. B. 192, 240, 480 Frames). Darum halten wir EINEN fertig
//   berechneten Block bereit (frameBuf_) und geben daraus Stück für Stück ab. Ist er leer,
//   wird der nächste Block berechnet. Dadurch entsteht keine zusätzliche Wartezeit, nur
//   gelegentlich ein etwas größerer Rechenaufwand in einem Callback.
// ---------------------------------------------------------------------------
#pragma once
#include <phonon.h>  // kommt aus steamaudio/include (siehe CMakeLists.txt)

#include <algorithm>
#include <atomic>
#include <cmath>
#include <vector>

class BinauralRenderer {
 public:
  explicit BinauralRenderer(float sampleRate) : sr_(sampleRate) {
    frameBuf_.assign(2 * kFrameSize, 0.0f);
  }
  ~BinauralRenderer() { shutdown(); }
  BinauralRenderer(const BinauralRenderer&) = delete;
  BinauralRenderer& operator=(const BinauralRenderer&) = delete;

  // Mono-Quelle (läuft in Schleife). Nur VOR dem Start des Audio-Streams aufrufen.
  void setSource(std::vector<float> mono) { src_ = std::move(mono); }

  // Position der Quelle relativ zum Kopf. Thread-sicher (Dart schreibt, Audio liest).
  void setPosition(float azimuthDeg, float distanceM) {
    azDeg_.store(azimuthDeg, std::memory_order_relaxed);
    dist_.store(distanceM, std::memory_order_relaxed);
  }

  // Richtet Steam Audio ein. Gibt false zurück, wenn etwas fehlschlägt (z. B. HRTF nicht ladbar).
  // Muss vor dem Start des Audio-Streams aufgerufen werden, NICHT im Audio-Thread:
  // hier wird Speicher reserviert, das darf der Audio-Thread nie.
  bool init() {
    shutdown();  // doppeltes init ist harmlos

    // 1. Context: das "Gehirn" von Steam Audio, einmal pro App.
    //    version muss STEAMAUDIO_VERSION sein (aus phonon_version.h). Damit prüft die Bibliothek,
    //    dass Header und .so zusammenpassen.
    IPLContextSettings contextSettings{};
    contextSettings.version = STEAMAUDIO_VERSION;
    if (iplContextCreate(&contextSettings, &context_) != IPL_STATUS_SUCCESS) return fail();

    // 2. Audioformat, das alle folgenden Objekte kennen müssen.
    IPLAudioSettings audioSettings{};
    audioSettings.samplingRate = static_cast<int>(sr_);
    audioSettings.frameSize = kFrameSize;

    // 3. HRTF: der Satz gemessener Ohrimpulsantworten. IPL_HRTFTYPE_DEFAULT = eingebaut,
    //    man braucht keine eigene SOFA-Datei. volume = 1.0 = unveränderte Lautstärke.
    IPLHRTFSettings hrtfSettings{};
    hrtfSettings.type = IPL_HRTFTYPE_DEFAULT;
    hrtfSettings.volume = 1.0f;
    if (iplHRTFCreate(context_, &audioSettings, &hrtfSettings, &hrtf_) != IPL_STATUS_SUCCESS)
      return fail();

    // 4. Der Binaural-Effekt selbst. Er merkt sich intern den Zustand zwischen den Blöcken,
    //    darum gibt es genau EINE Instanz pro Quelle.
    IPLBinauralEffectSettings effectSettings{};
    effectSettings.hrtf = hrtf_;
    if (iplBinauralEffectCreate(context_, &audioSettings, &effectSettings, &effect_) !=
        IPL_STATUS_SUCCESS)
      return fail();

    // 5. Ein- und Ausgangspuffer. Steam Audio nutzt "deinterleaved" Puffer: pro Kanal ein
    //    eigenes Array (data[0] = links, data[1] = rechts), nicht L,R,L,R wie Oboe.
    if (iplAudioBufferAllocate(context_, 1, kFrameSize, &inBuf_) != IPL_STATUS_SUCCESS)
      return fail();
    inAllocated_ = true;
    if (iplAudioBufferAllocate(context_, 2, kFrameSize, &outBuf_) != IPL_STATUS_SUCCESS)
      return fail();
    outAllocated_ = true;

    frameReadPos_ = kFrameSize;  // Blockpuffer leer: erster render()-Aufruf berechnet einen Block
    gain_ = -1.0f;               // -1 = noch nicht gesetzt, siehe processFrame()
    pos_ = 0;
    ready_ = true;
    return true;
  }

  // Gibt alles in umgekehrter Reihenfolge frei. Erst aufrufen, wenn der Audio-Stream
  // geschlossen ist (macht spatial_audio.cpp so).
  void shutdown() {
    ready_ = false;
    if (outAllocated_) { iplAudioBufferFree(context_, &outBuf_); outAllocated_ = false; }
    if (inAllocated_)  { iplAudioBufferFree(context_, &inBuf_);  inAllocated_ = false; }
    if (effect_)  iplBinauralEffectRelease(&effect_);  // setzt den Zeiger auf nullptr
    if (hrtf_)    iplHRTFRelease(&hrtf_);
    if (context_) iplContextRelease(&context_);
  }

  // Wird vom Audio-Thread aufgerufen. Schreibt `frames` Stereo-Frames (L,R,L,R,...) nach `out`.
  // Hier darf nichts reserviert, gesperrt oder gewartet werden.
  void render(float* out, int frames) {
    if (!ready_ || src_.empty()) {
      std::fill(out, out + 2 * frames, 0.0f);
      return;
    }
    for (int i = 0; i < frames; ++i) {
      if (frameReadPos_ >= kFrameSize) {  // Blockpuffer leer: nächsten Block berechnen
        processFrame();
        frameReadPos_ = 0;
      }
      out[2 * i]     = frameBuf_[2 * frameReadPos_];
      out[2 * i + 1] = frameBuf_[2 * frameReadPos_ + 1];
      ++frameReadPos_;
    }
  }

  // Blockgröße in Samples. 512 bei 48 kHz = 10,7 ms. Das ist ein typischer Wert der Doku.
  // Kleiner = geschmeidigere Richtungswechsel, aber mehr Rechenaufwand pro Sekunde.
  static constexpr int kFrameSize = 512;

 private:
  bool fail() { shutdown(); return false; }

  // Berechnet GENAU EINEN Block von kFrameSize Samples und legt ihn in frameBuf_ ab.
  void processFrame() {
    // --- 1. Richtung aus dem Winkel. Steam Audios Koordinaten: x = rechts, y = oben,
    //        -z = geradeaus. Azimut 0 = vorne, +90 = rechts, 180 = hinten.
    const float kPi = 3.14159265f;
    const float az = azDeg_.load(std::memory_order_relaxed) * kPi / 180.0f;
    IPLVector3 dir;
    dir.x = std::sin(az);
    dir.y = 0.0f;
    dir.z = -std::cos(az);

    // --- 2. Entfernung: Pegel 1/d, ab 1 m. Näher als 1 m bleibt er konstant.
    const float d = std::max(dist_.load(std::memory_order_relaxed), 0.1f);
    const float targetGain = 1.0f / std::max(d, 1.0f);
    if (gain_ < 0.0f) gain_ = targetGain;  // beim ersten Block direkt springen

    // --- 3. Mono-Quelle in den Eingangspuffer kopieren und dabei die Lautstärke weich
    //        vom alten zum neuen Wert ziehen (Rampe über den Block). Ein Sprung würde knacken.
    float* in = inBuf_.data[0];
    const int n = static_cast<int>(src_.size());
    for (int i = 0; i < kFrameSize; ++i) {
      const float t = static_cast<float>(i + 1) / kFrameSize;
      in[i] = src_[pos_] * (gain_ + (targetGain - gain_) * t);
      if (++pos_ >= n) pos_ = 0;
    }
    gain_ = targetGain;

    // --- 4. Der eigentliche HRTF-Schritt. Eingang: 1 Kanal, Ausgang: 2 Kanäle (links/rechts).
    IPLBinauralEffectParams params{};
    params.direction = dir;
    // BILINEAR mischt zwischen den nächsten gemessenen Richtungen: weicher bei Bewegung.
    // NEAREST wäre billiger, springt aber hörbar zwischen den Messpunkten.
    params.interpolation = IPL_HRTFINTERPOLATION_BILINEAR;
    params.spatialBlend = 1.0f;  // 1 = voll räumlich, 0 = unverändert
    params.hrtf = hrtf_;
    params.peakDelays = nullptr;  // optional, brauchen wir nicht
    iplBinauralEffectApply(effect_, &params, &inBuf_, &outBuf_);

    // --- 5. In das von Oboe erwartete Format bringen: L,R,L,R,...
    iplAudioBufferInterleave(context_, &outBuf_, frameBuf_.data());
  }

  float sr_;
  std::vector<float> src_;
  std::atomic<float> azDeg_{0.0f};
  std::atomic<float> dist_{1.0f};

  // Steam-Audio-Objekte (nur Dart-Thread in init/shutdown, danach nur Audio-Thread)
  IPLContext context_ = nullptr;
  IPLHRTF hrtf_ = nullptr;
  IPLBinauralEffect effect_ = nullptr;
  IPLAudioBuffer inBuf_{};
  IPLAudioBuffer outBuf_{};
  bool inAllocated_ = false;
  bool outAllocated_ = false;
  bool ready_ = false;

  // Zustand des Audio-Threads
  std::vector<float> frameBuf_;  // ein fertiger Block, interleaved, 2 * kFrameSize Floats
  int frameReadPos_ = kFrameSize;
  int pos_ = 0;
  float gain_ = -1.0f;
};