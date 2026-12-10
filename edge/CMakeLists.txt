cmake_minimum_required(VERSION 3.25)
project(winnow_edge VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(WINNOW_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
option(WINNOW_BUILD_TESTS "Build unit tests" ON)

add_library(winnow_warnings INTERFACE)
target_compile_options(winnow_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror)
if(WINNOW_SANITIZE)
  target_compile_options(winnow_warnings INTERFACE -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(winnow_warnings INTERFACE -fsanitize=address,undefined)
endif()

include(FetchContent)

# --- FFmpeg (system packages: libavformat-dev libavcodec-dev libavutil-dev libswscale-dev) ---
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBAV REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil libswscale)
pkg_check_modules(UPLOAD_DEPS REQUIRED IMPORTED_TARGET libcurl sqlite3)

# --- ONNX Runtime 1.32.0 (same version as ml/pyproject.toml) ---
# Official Microsoft NuGet package: C/C++ headers plus Linux x64 and arm64 libraries, pinned by hash.
set(WINNOW_ORT_VERSION 1.32.0)
FetchContent_Declare(onnxruntime
  URL https://api.nuget.org/v3-flatcontainer/microsoft.ml.onnxruntime/${WINNOW_ORT_VERSION}/microsoft.ml.onnxruntime.${WINNOW_ORT_VERSION}.nupkg
  URL_HASH SHA256=a9150bc2992cbbb6722070da9910e1ffa989a8bfc67bdd5bb8e745ca755641db
  DOWNLOAD_NAME onnxruntime-${WINNOW_ORT_VERSION}.zip
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(onnxruntime)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
  set(WINNOW_ORT_ARCH linux-x64)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
  set(WINNOW_ORT_ARCH linux-arm64)
else()
  message(FATAL_ERROR "no ONNX Runtime build for ${CMAKE_SYSTEM_PROCESSOR}")
endif()
# The package names the file libonnxruntime.so but its SONAME is libonnxruntime.so.1: provide that name.
set(WINNOW_ORT_LIB ${CMAKE_BINARY_DIR}/ort/libonnxruntime.so.1)
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/ort)
file(COPY_FILE ${onnxruntime_SOURCE_DIR}/runtimes/${WINNOW_ORT_ARCH}/native/libonnxruntime.so ${WINNOW_ORT_LIB}
     ONLY_IF_DIFFERENT)
add_library(onnxruntime SHARED IMPORTED)
set_target_properties(onnxruntime PROPERTIES
  IMPORTED_LOCATION ${WINNOW_ORT_LIB}
  IMPORTED_SONAME libonnxruntime.so.1
  INTERFACE_INCLUDE_DIRECTORIES ${onnxruntime_SOURCE_DIR}/build/native/include)

configure_file(include/winnow/version.hpp.in ${CMAKE_BINARY_DIR}/generated/winnow/version.hpp @ONLY)

add_library(winnow_core
  src/version.cpp
  src/av.cpp
  src/demux.cpp
  src/decode.cpp
  src/stage0.cpp
  src/detector.cpp
  src/pipeline.cpp
  src/speed_track.cpp
  src/geo.cpp
  src/hungarian.cpp
  src/kalman.cpp
  src/tracker.cpp
  src/replay_log.cpp
  src/risk.cpp
  src/clip.cpp
  src/remux.cpp
  src/privacy.cpp
  src/scheduler.cpp
  src/sha256.cpp
  src/uploader.cpp
  src/upload_sim.cpp)
target_include_directories(winnow_core PUBLIC include ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(winnow_core PUBLIC PkgConfig::LIBAV onnxruntime PRIVATE PkgConfig::UPLOAD_DEPS winnow_warnings)
find_package(Threads REQUIRED)
target_link_libraries(winnow_core PUBLIC Threads::Threads)

# --- Plate detector for blurring (S8): downloaded, checked by SHA-256, never committed or redistributed
# (open-image-models; code MIT, weights' licence and training data not stated: models/README.md).
set(WINNOW_PLATE_MODEL ${CMAKE_BINARY_DIR}/models/yolo-v9-t-640-license-plates-end2end.onnx)
if(NOT EXISTS ${WINNOW_PLATE_MODEL})
  file(DOWNLOAD
    https://github.com/ankandrew/open-image-models/releases/download/assets/yolo-v9-t-640-license-plates-end2end.onnx
    ${WINNOW_PLATE_MODEL}
    EXPECTED_HASH SHA256=c3c1026ca7d0585dd88084d68182dd897113712fa734ae1557ca70174440c076
    TLS_VERIFY ON)
endif()
set(WINNOW_FACE_MODEL ${CMAKE_CURRENT_SOURCE_DIR}/models/face_detection_yunet_2023mar_dynamic.onnx)

add_executable(winnow_edge apps/winnow_edge.cpp)
target_link_libraries(winnow_edge PRIVATE winnow_core winnow_warnings)

if(WINNOW_BUILD_TESTS)
  FetchContent_Declare(googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.18.0.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(googletest)
  enable_testing()
  add_executable(winnow_tests
    tests/test_version.cpp
    tests/test_mailbox.cpp
    tests/test_replay_clock.cpp
    tests/test_stage0.cpp
    tests/test_postprocess.cpp
    tests/test_video.cpp
    tests/test_detector.cpp
    tests/test_pipeline.cpp
    tests/test_speed_track.cpp
    tests/test_geo.cpp
    tests/test_hungarian.cpp
    tests/test_kalman.cpp
    tests/test_tracker.cpp
    tests/test_replay_log.cpp
    tests/test_risk.cpp
    tests/test_clip.cpp
    tests/test_privacy.cpp
    tests/test_scheduler.cpp
    tests/test_upload.cpp)
  target_link_libraries(winnow_tests PRIVATE winnow_core winnow_warnings GTest::gtest_main PkgConfig::UPLOAD_DEPS)
  # Tests use C++20 designated initializers that intentionally keep default member values.
  target_compile_options(winnow_tests PRIVATE -Wno-missing-field-initializers)
  target_compile_definitions(winnow_tests PRIVATE
    WINNOW_MODEL_PATH="${CMAKE_CURRENT_SOURCE_DIR}/models/winnow_yolo11n_int8.onnx"
    WINNOW_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data"
    WINNOW_FACE_MODEL="${WINNOW_FACE_MODEL}"
    WINNOW_PLATE_MODEL="${WINNOW_PLATE_MODEL}")
  include(GoogleTest)
  gtest_discover_tests(winnow_tests DISCOVERY_TIMEOUT 60)

  # ONNX Runtime telemetry must stay off: a run with a fresh HOME must leave no event store behind.
  add_test(NAME NoOrtTelemetryStore COMMAND sh -c
    "h=$(mktemp -d) && HOME=$h XDG_CACHE_HOME=$h/.cache $<TARGET_FILE:winnow_edge> replay --video \"$1\" \
     --model ${CMAKE_CURRENT_SOURCE_DIR}/models/winnow_yolo11n_int8.onnx --speed 0 --max-seconds 1 >/dev/null \
     && test -z \"$(find $h -path '*onnxruntime*' | head -1)\" && rm -rf $h"
    sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/tiny.mp4)
endif()
