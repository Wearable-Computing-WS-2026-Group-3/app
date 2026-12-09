// ---------------------------------------------------------------------------
// Öffentliche C-Schnittstelle des nativen Audio-Renderers.
//
// WICHTIG für FFI: Dart kann nur C-Funktionen aufrufen, keine C++-Klassen.
// Darum "extern "C"": das verhindert Name-Mangling (aus sa_start würde sonst
// ein kryptischer Symbolname), sodass Dart die Funktion per Namen findet.
// ---------------------------------------------------------------------------
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Sorgt dafür, dass das Symbol in der .so sichtbar bleibt und der Linker es
// nicht wegoptimiert, weil es aus C++-Sicht nirgends aufgerufen wird.
#define SA_EXPORT __attribute__((visibility("default"))) __attribute__((used))

// Startet die Audioausgabe.
//  samples: Mono-Audio als float (-1..1), 48000 Hz. nullptr = eingebautes
//           Testsignal (rhythmische Rauschimpulse, gut zum Orten).
//  count:   Anzahl der Samples.
// Die Daten werden kopiert, der Aufrufer darf den Speicher danach freigeben.
// Rückgabe: 0 = OK, negativ = Fehler.
SA_EXPORT int32_t sa_start(const float* samples, int32_t count);

// Setzt die Position der Schallquelle relativ zum Kopf.
//  azimuth_deg: 0 = geradeaus, +90 = rechts, -90 = links, 180 = hinten
//  distance_m:  Abstand in Metern
// Darf beliebig oft und von jedem Thread aufgerufen werden (thread-sicher).
SA_EXPORT void sa_set_position(float azimuth_deg, float distance_m);

// Stoppt die Audioausgabe und gibt den Stream frei.
SA_EXPORT void sa_stop(void);

#ifdef __cplusplus
}
#endif
