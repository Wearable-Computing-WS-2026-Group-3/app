cmake_minimum_required(VERSION 3.10)
project(spatial_audio LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Baut libspatial_audio.so. Dart lädt genau diese Datei per DynamicLibrary.open().
add_library(spatial_audio SHARED spatial_audio.cpp)

# Oboe kommt als fertiges Paket über Gradle (Prefab, siehe android/app/build.gradle).
find_package(oboe REQUIRED CONFIG)

# Steam Audio: fertige libphonon.so aus jniLibs/<ABI>/ einbinden.
# ${ANDROID_ABI} ist je Durchlauf z. B. arm64-v8a, CMake läuft einmal pro Architektur.
add_library(phonon SHARED IMPORTED)
set_target_properties(phonon PROPERTIES
    IMPORTED_LOCATION ${CMAKE_CURRENT_SOURCE_DIR}/../jniLibs/${ANDROID_ABI}/libphonon.so)

# Findet #include <phonon.h>
target_include_directories(spatial_audio PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/steamaudio/include)

target_link_libraries(spatial_audio oboe::oboe phonon log)

# 16-KB-Speicherseiten (Google Play). Neuere NDKs machen das selbst, ältere brauchen die Zeile.
target_link_options(spatial_audio PRIVATE "-Wl,-z,max-page-size=16384")