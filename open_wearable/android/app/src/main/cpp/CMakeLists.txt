cmake_minimum_required(VERSION 3.10)
project(spatial_audio LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Builds libspatial_audio.so. Dart loads exactly this file via DynamicLibrary.open().
add_library(spatial_audio SHARED spatial_audio.cpp)

# Oboe comes as a prebuilt package via Gradle (Prefab, see android/app/build.gradle).
find_package(oboe REQUIRED CONFIG)

# Steam Audio: import the prebuilt libphonon.so from jniLibs/<ABI>/.
# ${ANDROID_ABI} is e.g. arm64-v8a, CMake runs once per architecture.
add_library(phonon SHARED IMPORTED)
set_target_properties(phonon PROPERTIES
    IMPORTED_LOCATION ${CMAKE_CURRENT_SOURCE_DIR}/../jniLibs/${ANDROID_ABI}/libphonon.so)

# Makes #include <phonon.h> work
target_include_directories(spatial_audio PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/steamaudio/include)

target_link_libraries(spatial_audio oboe::oboe phonon log)

# 16 KB memory pages (Google Play). Newer NDKs do this by themselves, older ones need this line.
target_link_options(spatial_audio PRIVATE "-Wl,-z,max-page-size=16384")