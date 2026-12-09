// ---------------------------------------------------------------------------
// Android-Anbindung über Oboe (läuft ab API 21) + C-Funktionen für Dart.
//
// Oboe ist Googles Audio-Bibliothek für Low-Latency-Audio. Sie wählt selbst:
//   - Android 8.1+ : AAudio (schnell)
//   - älter        : OpenSL ES (etwas mehr Latenz)
// Unser Code bleibt für beide Fälle identisch.
//
// Threads:
//   - Dart-Thread:  ruft sa_start / sa_set_position / sa_stop auf.
//   - Audio-Thread: wird von Oboe gestartet und ruft onAudioReady() im Takt der
//                   Hardware auf (alle paar Millisekunden). Läuft komplett nativ.
// ---------------------------------------------------------------------------
#include "spatial_audio.h"

#include <android/log.h>
#include <oboe/Oboe.h>

#include <memory>
#include <mutex>
#include <vector>

#include "renderer.h"

#define LOG_TAG "SpatialAudio"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace {

constexpr int kSampleRate = 48000;

// Eingebautes Testsignal: 60-ms-Rauschimpulse mit Abklingen, alle 0,5 s.
// Rauschen mit scharfen Einsätzen ist leicht zu orten (Sinus dagegen kaum).
std::vector<float> makeTestSignal() {
  std::vector<float> s(kSampleRate * 2, 0.0f);
  uint32_t rng = 12345;
  const int burst = kSampleRate * 60 / 1000;
  for (int start = 0; start < static_cast<int>(s.size()); start += kSampleRate / 2) {
    for (int i = 0; i < burst && start + i < static_cast<int>(s.size()); ++i) {
      rng = rng * 1664525u + 1013904223u;  // einfacher Zufallsgenerator (LCG)
      float noise = (static_cast<float>(rng >> 8) / 8388608.0f) - 1.0f;
      float env = 1.0f - static_cast<float>(i) / burst;
      s[start + i] = 0.5f * noise * env;
    }
  }
  return s;
}

// Oboe ruft diese Klasse auf. Sie verbindet die Hardware mit unserem Renderer.
class Callback : public oboe::AudioStreamDataCallback,
                 public oboe::AudioStreamErrorCallback {
 public:
  explicit Callback(BinauralRenderer* r) : renderer_(r) {}

  // Die Hardware braucht numFrames neue Stereo-Frames. Sofort liefern, nie warten.
  oboe::DataCallbackResult onAudioReady(oboe::AudioStream*, void* audioData,
                                        int32_t numFrames) override {
    renderer_->render(static_cast<float*>(audioData), numFrames);
    return oboe::DataCallbackResult::Continue;
  }

  // z. B. Kopfhörer abgesteckt. Produktiv: hier den Stream auf einem anderen
  // Thread neu starten (nicht direkt im Callback).
  void onErrorAfterClose(oboe::AudioStream*, oboe::Result error) override {
    LOGE("Oboe error: %s", oboe::convertToText(error));
  }

 private:
  BinauralRenderer* renderer_;
};

// Der Mutex schützt nur Start/Stop/Position gegeneinander (Dart-Seite).
// Der Audio-Thread nimmt ihn NIE, er darf nie warten.
std::mutex g_mutex;
std::unique_ptr<BinauralRenderer> g_renderer;
std::shared_ptr<Callback> g_callback;
std::shared_ptr<oboe::AudioStream> g_stream;

void stopLocked() {
  if (g_stream) {
    g_stream->requestStop();
    g_stream->close();  // wartet, bis der Audio-Thread beendet ist
    g_stream.reset();
  }
  // Erst NACH dem Schließen freigeben, sonst greift der Audio-Thread ins Leere.
  g_callback.reset();
  g_renderer.reset();
}

}  // namespace

extern "C" {

SA_EXPORT int32_t sa_start(const float* samples, int32_t count) {
  std::lock_guard<std::mutex> lock(g_mutex);
  stopLocked();  // doppelter Start ist harmlos

  g_renderer = std::make_unique<BinauralRenderer>(static_cast<float>(kSampleRate));
  // Steam Audio einrichten (Context, HRTF, Effekt). Das reserviert Speicher und darf
  // deshalb NICHT im Audio-Thread passieren, sondern hier, vor dem Öffnen des Streams.
  if (!g_renderer->init()) {
    LOGE("Steam Audio init failed");
    g_renderer.reset();
    return -4;
  }
  if (samples != nullptr && count > 0) {
    g_renderer->setSource(std::vector<float>(samples, samples + count));  // kopiert
  } else {
    g_renderer->setSource(makeTestSignal());
  }
  g_callback = std::make_shared<Callback>(g_renderer.get());

  oboe::AudioStreamBuilder builder;
  builder.setDirection(oboe::Direction::Output)
      ->setPerformanceMode(oboe::PerformanceMode::LowLatency)
      ->setSharingMode(oboe::SharingMode::Shared)
      ->setFormat(oboe::AudioFormat::Float)
      ->setChannelCount(oboe::ChannelCount::Stereo)  // links/rechts für Kopfhörer
      ->setSampleRate(kSampleRate)
      // Erlaubt Oboe, Format/Kanäle/Samplerate bei Bedarf umzurechnen. Wichtig auf
      // alten Geräten (OpenSL ES), die kein Float oder kein 48 kHz anbieten.
      ->setFormatConversionAllowed(true)
      ->setChannelConversionAllowed(true)
      ->setSampleRateConversionQuality(oboe::SampleRateConversionQuality::Medium)
      ->setDataCallback(g_callback)
      ->setErrorCallback(g_callback);

  oboe::Result res = builder.openStream(g_stream);
  if (res != oboe::Result::OK) {
    LOGE("openStream failed: %s", oboe::convertToText(res));
    g_stream.reset();
    g_callback.reset();
    g_renderer.reset();
    return -2;
  }

  // Kleiner Puffer = geringe Latenz. 2 Bursts sind meist ein guter Kompromiss
  // zwischen Latenz und Knackser-Freiheit.
  g_stream->setBufferSizeInFrames(g_stream->getFramesPerBurst() * 2);

  res = g_stream->requestStart();
  if (res != oboe::Result::OK) {
    LOGE("requestStart failed: %s", oboe::convertToText(res));
    stopLocked();
    return -3;
  }
  return 0;
}

SA_EXPORT void sa_set_position(float azimuth_deg, float distance_m) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_renderer) g_renderer->setPosition(azimuth_deg, distance_m);
}

SA_EXPORT void sa_stop(void) {
  std::lock_guard<std::mutex> lock(g_mutex);
  stopLocked();
}

}  // extern "C"