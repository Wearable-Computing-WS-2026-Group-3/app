// ---------------------------------------------------------------------------
// Public C interface of the native audio renderer.
//
// IMPORTANT for FFI: Dart can only call C functions, not C++ classes.
// That is why "extern "C"" is used: it prevents name mangling (sa_start would otherwise
// become a cryptic symbol name), so Dart can find the function by name.
// ---------------------------------------------------------------------------
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Keeps the symbol visible in the .so and stops the linker from optimizing it away
// just because nothing calls it from the C++ side.
#define SA_EXPORT __attribute__((visibility("default"))) __attribute__((used))

// Starts audio output.
//  samples: mono audio as float (-1..1), 48000 Hz. nullptr = built-in
//           test signal (rhythmic noise bursts, easy to localize).
//  count:   number of samples.
// The data is copied, the caller may free the memory afterwards.
// Returns: 0 = OK, negative = error.
SA_EXPORT int32_t sa_start(const float* samples, int32_t count);

// Sets the position of the sound source relative to the head.
//  azimuth_deg: 0 = straight ahead, +90 = right, -90 = left, 180 = behind
//  distance_m:  distance in meters
// May be called as often as needed and from any thread (thread-safe).
SA_EXPORT void sa_set_position(float azimuth_deg, float distance_m);

// Stops audio output and releases the stream.
SA_EXPORT void sa_stop(void);

// Renders the built-in test signal (noise bursts) at a fixed position into a WAV file
// (stereo, 16 bit, 48 kHz) WITHOUT audio output. Uses the same renderer as live output.
//  path: target file (UTF-8), seconds: duration.
// Returns: 0 = OK, -1 = file not writable, -2 = renderer init failed,
//          -3 = write error, -4 = invalid parameters.
SA_EXPORT int32_t sa_render_wav(const char* path, float azimuth_deg, float distance_m,
                                float seconds);

#ifdef __cplusplus
}
#endif