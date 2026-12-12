// ---------------------------------------------------------------------------
// Android integration via Oboe (works from API 21) + C functions for Dart.
//
// Oboe is Google's audio library for low-latency audio. It picks the backend itself:
//   - Android 8.1+ : AAudio (fast)
//   - older        : OpenSL ES (slightly more latency)
// Our code stays identical for both cases.
//
// Threads:
//   - Dart thread:  calls sa_start / sa_set_position / sa_stop.
//   - Audio thread: started by Oboe, calls onAudioReady() in step with the hardware
//                   (every few milliseconds). Runs entirely natively.
// ---------------------------------------------------------------------------
#include "spatial_audio.h"

#include <android/log.h>
#include <oboe/Oboe.h>

#include <memory>
#include <mutex>
#include <vector>

#include "offline_render.h"
#include "renderer.h"

#define LOG_TAG "SpatialAudio"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace {

constexpr int kSampleRate = 48000;

// Built-in test signal: 60 ms noise bursts with decay, every 0.5 s.
// Noise with sharp onsets is easy to localize (a sine tone is hardly localizable).
std::vector<float> makeTestSignal() {
  std::vector<float> s(kSampleRate * 2, 0.0f);
  uint32_t rng = 12345;
  const int burst = kSampleRate * 60 / 1000;
  for (int start = 0; start < static_cast<int>(s.size()); start += kSampleRate / 2) {
    for (int i = 0; i < burst && start + i < static_cast<int>(s.size()); ++i) {
      rng = rng * 1664525u + 1013904223u;  // simple random number generator (LCG)
      float noise = (static_cast<float>(rng >> 8) / 8388608.0f) - 1.0f;
      float env = 1.0f - static_cast<float>(i) / burst;
      s[start + i] = 0.5f * noise * env;
    }
  }
  return s;
}

// Oboe calls this class. It connects the hardware to our renderer.
class Callback : public oboe::AudioStreamDataCallback,
                 public oboe::AudioStreamErrorCallback {
 public:
  explicit Callback(BinauralRenderer* r) : renderer_(r) {}

  // The hardware needs numFrames new stereo frames. Deliver immediately, never wait.
  oboe::DataCallbackResult onAudioReady(oboe::AudioStream*, void* audioData,
                                        int32_t numFrames) override {
    renderer_->render(static_cast<float*>(audioData), numFrames);
    return oboe::DataCallbackResult::Continue;
  }

  // E.g. headphones unplugged. For production: restart the stream from another
  // thread here (not directly inside the callback).
  void onErrorAfterClose(oboe::AudioStream*, oboe::Result error) override {
    LOGE("Oboe error: %s", oboe::convertToText(error));
  }

 private:
  BinauralRenderer* renderer_;
};

// The mutex only protects start/stop/position against each other (Dart side).
// The audio thread NEVER takes it, it must never wait.
std::mutex g_mutex;
std::unique_ptr<BinauralRenderer> g_renderer;
std::shared_ptr<Callback> g_callback;
std::shared_ptr<oboe::AudioStream> g_stream;

void stopLocked() {
  if (g_stream) {
    g_stream->requestStop();
    g_stream->close();  // waits until the audio thread has finished
    g_stream.reset();
  }
  // Only release AFTER closing, otherwise the audio thread would access freed memory.
  g_callback.reset();
  g_renderer.reset();
}

}  // namespace

extern "C" {

SA_EXPORT int32_t sa_start(const float* samples, int32_t count) {
  std::lock_guard<std::mutex> lock(g_mutex);
  stopLocked();  // starting twice is harmless

  g_renderer = std::make_unique<BinauralRenderer>(static_cast<float>(kSampleRate));
  // Set up Steam Audio (context, HRTF, effect). This allocates memory and therefore must
  // NOT happen on the audio thread, but here, before the stream is opened.
  if (!g_renderer->init()) {
    LOGE("Steam Audio init failed");
    g_renderer.reset();
    return -4;
  }
  if (samples != nullptr && count > 0) {
    g_renderer->setSource(std::vector<float>(samples, samples + count));  // copies
  } else {
    g_renderer->setSource(makeTestSignal());
  }
  g_callback = std::make_shared<Callback>(g_renderer.get());

  oboe::AudioStreamBuilder builder;
  builder.setDirection(oboe::Direction::Output)
      ->setPerformanceMode(oboe::PerformanceMode::LowLatency)
      ->setSharingMode(oboe::SharingMode::Shared)
      ->setFormat(oboe::AudioFormat::Float)
      ->setChannelCount(oboe::ChannelCount::Stereo)  // left/right for headphones
      ->setSampleRate(kSampleRate)
      // Lets Oboe convert format/channels/sample rate if needed. Important on old
      // devices (OpenSL ES) that offer neither float nor 48 kHz.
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

  // Small buffer = low latency. 2 bursts is usually a good compromise
  // between latency and freedom from glitches.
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

// Independent of the live stream: own renderer, own Steam Audio objects, no mutex needed.
SA_EXPORT int32_t sa_render_wav(const char* path, float azimuth_deg, float distance_m,
                                float seconds) {
  return offline::renderToWavFile(path, makeTestSignal(), azimuth_deg, distance_m, seconds,
                                  kSampleRate);
}

}