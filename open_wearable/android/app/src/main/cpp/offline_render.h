// ---------------------------------------------------------------------------
// Offline rendering: uses the BinauralRenderer to create a WAV file, WITHOUT audio output.
//
// Why a separate function? The renderer is independent of Oboe. It delivers blocks of
// stereo samples on request. Instead of sending them to the headphones, we write them to
// a file here. That way you hear exactly what will later be played live (same code)
// and can compare angles at your leisure.
//
// The level is deliberately NOT normalized: all files use the same source signal, so
// loudness differences between angles (e.g. caused by the HRTF) are preserved.
// Values beyond +-1 are clamped so nothing overflows.
// ---------------------------------------------------------------------------
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "renderer.h"

namespace offline {

inline void put16(FILE* f, uint16_t v) { std::fputc(v & 255, f); std::fputc(v >> 8, f); }
inline void put32(FILE* f, uint32_t v) { put16(f, v & 0xffff); put16(f, v >> 16); }

// Returns: 0 = OK, -1 = file not writable, -2 = renderer init failed,
//          -3 = write error, -4 = invalid parameters.
inline int32_t renderToWavFile(const char* path, const std::vector<float>& mono,
                               float azimuthDeg, float distanceM, float seconds,
                               int sampleRate = 48000) {
  if (path == nullptr || mono.empty() || !(seconds > 0.0f) || !std::isfinite(azimuthDeg) ||
      !std::isfinite(distanceM))
    return -4;

  BinauralRenderer r(static_cast<float>(sampleRate));
  if (!r.init()) return -2;
  r.setSource(mono);
  r.setPosition(azimuthDeg, distanceM);

  const int total = static_cast<int>(seconds * static_cast<float>(sampleRate));
  std::vector<float> out(2 * static_cast<size_t>(total));
  const int block = 480;  // any size works, the renderer buffers internally
  for (int done = 0; done < total; done += block)
    r.render(&out[2 * static_cast<size_t>(done)], std::min(block, total - done));

  FILE* f = std::fopen(path, "wb");
  if (!f) return -1;
  const uint32_t bytes = static_cast<uint32_t>(out.size() * 2);
  std::fwrite("RIFF", 1, 4, f); put32(f, 36 + bytes); std::fwrite("WAVEfmt ", 1, 8, f);
  put32(f, 16); put16(f, 1);  // PCM
  put16(f, 2);                // stereo
  put32(f, static_cast<uint32_t>(sampleRate));
  put32(f, static_cast<uint32_t>(sampleRate) * 4);
  put16(f, 4); put16(f, 16);
  std::fwrite("data", 1, 4, f); put32(f, bytes);
  for (float v : out) {
    const float c = std::max(-1.0f, std::min(1.0f, v));
    put16(f, static_cast<uint16_t>(static_cast<int16_t>(std::lround(c * 32767.0f))));
  }
  const bool bad = std::ferror(f) != 0;
  std::fclose(f);
  return bad ? -3 : 0;
}

}