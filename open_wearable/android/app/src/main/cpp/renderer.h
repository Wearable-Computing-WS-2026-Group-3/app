// ---------------------------------------------------------------------------
// BinauralRenderer using Steam Audio (HRTF).
//
// Same interface as the earlier version (setSource, setPosition, render), so
// spatial_audio.cpp and the Dart code stay almost unchanged.
// The only new part is init(): Steam Audio has to be set up once, and that can fail.
//
// WHAT STEAM AUDIO DOES
//   Instead of estimating delay/level/low-pass ourselves (old version), Steam Audio
//   convolves the mono signal with measured ear impulse responses (HRTF) for the requested
//   direction. This also yields elevation and front/back cues that our simple model lacked.
//   NOT included is distance: Steam Audio's binaural effect only knows the DIRECTION.
//   We therefore apply the level drop with distance ourselves (factor 1/d).
//
// THE THREE STEPS
//   1. init()         (Dart thread, once):     create context, HRTF, effect and buffers.
//   2. processFrame() (audio thread, repeated): process exactly kFrameSize samples.
//   3. shutdown()     (Dart thread, at the end): release everything again.
//
// WHY A BLOCK BUFFER
//   Steam Audio always works with a fixed block size (kFrameSize), but Oboe calls us with
//   varying sizes (e.g. 192, 240, 480 frames). So we keep ONE fully computed block ready
//   (frameBuf_) and hand it out piece by piece. When it runs empty, the next block is
//   computed. This adds no extra latency, only an occasionally larger amount of work in
//   a single callback.
// ---------------------------------------------------------------------------
#pragma once
#include <phonon.h>  // comes from steamaudio/include (see CMakeLists.txt)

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

  // Mono source (plays in a loop). Only call BEFORE the audio stream is started.
  void setSource(std::vector<float> mono) { src_ = std::move(mono); }

  // Position of the source relative to the head. Thread-safe (Dart writes, audio thread reads).
  void setPosition(float azimuthDeg, float distanceM) {
    azDeg_.store(azimuthDeg, std::memory_order_relaxed);
    dist_.store(distanceM, std::memory_order_relaxed);
  }

  // Sets up Steam Audio. Returns false if anything fails (e.g. HRTF cannot be loaded).
  // Must be called before the audio stream starts, NOT on the audio thread:
  // it allocates memory, which the audio thread must never do.
  bool init() {
    shutdown();  // calling init twice is harmless

    // 1. Context: the "brain" of Steam Audio, once per app.
    //    version must be STEAMAUDIO_VERSION (from phonon_version.h). The library uses it to
    //    check that header and .so match.
    IPLContextSettings contextSettings{};
    contextSettings.version = STEAMAUDIO_VERSION;
    if (iplContextCreate(&contextSettings, &context_) != IPL_STATUS_SUCCESS) return fail();

    // 2. Audio format that all following objects need to know.
    IPLAudioSettings audioSettings{};
    audioSettings.samplingRate = static_cast<int>(sr_);
    audioSettings.frameSize = kFrameSize;

    // 3. HRTF: the set of measured ear impulse responses. IPL_HRTFTYPE_DEFAULT = built in,
    //    no custom SOFA file needed. volume = 1.0 = unchanged loudness.
    IPLHRTFSettings hrtfSettings{};
    hrtfSettings.type = IPL_HRTFTYPE_DEFAULT;
    hrtfSettings.volume = 1.0f;
    if (iplHRTFCreate(context_, &audioSettings, &hrtfSettings, &hrtf_) != IPL_STATUS_SUCCESS)
      return fail();

    // 4. The binaural effect itself. It keeps internal state between blocks, so there is
    //    exactly ONE instance per source.
    IPLBinauralEffectSettings effectSettings{};
    effectSettings.hrtf = hrtf_;
    if (iplBinauralEffectCreate(context_, &audioSettings, &effectSettings, &effect_) !=
        IPL_STATUS_SUCCESS)
      return fail();

    // 5. Input and output buffers. Steam Audio uses "deinterleaved" buffers: one array per
    //    channel (data[0] = left, data[1] = right), not L,R,L,R like Oboe.
    if (iplAudioBufferAllocate(context_, 1, kFrameSize, &inBuf_) != IPL_STATUS_SUCCESS)
      return fail();
    inAllocated_ = true;
    if (iplAudioBufferAllocate(context_, 2, kFrameSize, &outBuf_) != IPL_STATUS_SUCCESS)
      return fail();
    outAllocated_ = true;

    frameReadPos_ = kFrameSize;  // block buffer empty: first render() call computes a block
    gain_ = -1.0f;               // -1 = not set yet, see processFrame()
    pos_ = 0;
    ready_ = true;
    return true;
  }

  // Releases everything in reverse order. Only call once the audio stream is closed
  // (spatial_audio.cpp does it that way).
  void shutdown() {
    ready_ = false;
    if (outAllocated_) { iplAudioBufferFree(context_, &outBuf_); outAllocated_ = false; }
    if (inAllocated_)  { iplAudioBufferFree(context_, &inBuf_);  inAllocated_ = false; }
    if (effect_)  iplBinauralEffectRelease(&effect_);  // sets the pointer to nullptr
    if (hrtf_)    iplHRTFRelease(&hrtf_);
    if (context_) iplContextRelease(&context_);
  }

  // Called by the audio thread. Writes `frames` stereo frames (L,R,L,R,...) to `out`.
  // Nothing may be allocated, locked or waited for here.
  void render(float* out, int frames) {
    if (!ready_ || src_.empty()) {
      std::fill(out, out + 2 * frames, 0.0f);
      return;
    }
    for (int i = 0; i < frames; ++i) {
      if (frameReadPos_ >= kFrameSize) {  // block buffer empty: compute the next block
        processFrame();
        frameReadPos_ = 0;
      }
      out[2 * i]     = frameBuf_[2 * frameReadPos_];
      out[2 * i + 1] = frameBuf_[2 * frameReadPos_ + 1];
      ++frameReadPos_;
    }
  }

  // Block size in samples. 512 at 48 kHz = 10.7 ms. This is a typical value from the docs.
  // Smaller = smoother direction changes, but more processing work per second.
  static constexpr int kFrameSize = 512;

 private:
  bool fail() { shutdown(); return false; }

  // Computes EXACTLY ONE block of kFrameSize samples and stores it in frameBuf_.
  void processFrame() {
    // --- 1. Direction from the angle. Steam Audio coordinates: x = right, y = up,
    //        -z = straight ahead. Azimuth 0 = front, +90 = right, 180 = behind.
    const float kPi = 3.14159265f;
    const float az = azDeg_.load(std::memory_order_relaxed) * kPi / 180.0f;
    IPLVector3 dir;
    dir.x = std::sin(az);
    dir.y = 0.0f;
    dir.z = -std::cos(az);

    // --- 2. Distance: level 1/d, starting at 1 m. Closer than 1 m the level stays constant.
    const float d = std::max(dist_.load(std::memory_order_relaxed), 0.1f);
    const float targetGain = 1.0f / std::max(d, 1.0f);
    if (gain_ < 0.0f) gain_ = targetGain;  // jump directly to the target in the first block

    // --- 3. Copy the mono source into the input buffer and smoothly ramp the volume from
    //        the old to the new value across the block. A jump would click.
    float* in = inBuf_.data[0];
    const int n = static_cast<int>(src_.size());
    for (int i = 0; i < kFrameSize; ++i) {
      const float t = static_cast<float>(i + 1) / kFrameSize;
      in[i] = src_[pos_] * (gain_ + (targetGain - gain_) * t);
      if (++pos_ >= n) pos_ = 0;
    }
    gain_ = targetGain;

    // --- 4. The actual HRTF step. Input: 1 channel, output: 2 channels (left/right).
    IPLBinauralEffectParams params{};
    params.direction = dir;
    // BILINEAR blends between the nearest measured directions: smoother during movement.
    // NEAREST would be cheaper, but audibly jumps between measurement points.
    params.interpolation = IPL_HRTFINTERPOLATION_BILINEAR;
    params.spatialBlend = 1.0f;  // 1 = fully spatial, 0 = unchanged
    params.hrtf = hrtf_;
    params.peakDelays = nullptr;  // optional, not needed here
    iplBinauralEffectApply(effect_, &params, &inBuf_, &outBuf_);

    // --- 5. Convert to the format Oboe expects: L,R,L,R,...
    iplAudioBufferInterleave(context_, &outBuf_, frameBuf_.data());
  }

  float sr_;
  std::vector<float> src_;
  std::atomic<float> azDeg_{0.0f};
  std::atomic<float> dist_{1.0f};

  // Steam Audio objects (Dart thread in init/shutdown only, audio thread afterwards)
  IPLContext context_ = nullptr;
  IPLHRTF hrtf_ = nullptr;
  IPLBinauralEffect effect_ = nullptr;
  IPLAudioBuffer inBuf_{};
  IPLAudioBuffer outBuf_{};
  bool inAllocated_ = false;
  bool outAllocated_ = false;
  bool ready_ = false;

  // State of the audio thread
  std::vector<float> frameBuf_;  // one finished block, interleaved, 2 * kFrameSize floats
  int frameReadPos_ = kFrameSize;
  int pos_ = 0;
  float gain_ = -1.0f;
};