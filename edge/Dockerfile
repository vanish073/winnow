# Vehicle-side runtime image: the replay binary, FFmpeg 6.1 (with libx264 for the blurred clips) and
# ONNX Runtime 1.32.0 on Ubuntu 24.04, with the vehicle, face and plate models in /models.
# Build: docker build -t winnow-edge edge
FROM ubuntu:24.04 AS build
RUN apt-get update && apt-get install -y --no-install-recommends \
      cmake g++ make pkg-config ca-certificates \
      libavformat-dev libavcodec-dev libavutil-dev libswscale-dev libcurl4-openssl-dev libsqlite3-dev \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY CMakeLists.txt ./
COPY include include
COPY src src
COPY apps apps
COPY models/face_detection_yunet_2023mar_dynamic.onnx models/
# The ONNX Runtime package is cached between builds (FetchContent checks its SHA-256 either way).
RUN --mount=type=cache,target=/deps \
    cmake -S . -B /build -DCMAKE_BUILD_TYPE=Release -DWINNOW_BUILD_TESTS=OFF -DFETCHCONTENT_BASE_DIR=/deps \
    && cmake --build /build -j"$(nproc)" \
    && install -D /build/winnow_edge /out/bin/winnow_edge \
    && install -D /build/ort/libonnxruntime.so.1 /out/lib/libonnxruntime.so.1 \
    && install -D /build/models/yolo-v9-t-640-license-plates-end2end.onnx /out/models/yolo-v9-t-640-license-plates-end2end.onnx

FROM ubuntu:24.04
RUN apt-get update && apt-get install -y --no-install-recommends \
      libavformat60 libavcodec60 libavutil58 libswscale7 libx264-164 libcurl4t64 libsqlite3-0 ca-certificates \
    && rm -rf /var/lib/apt/lists/* && useradd -r -u 10001 winnow
COPY --from=build /out/bin/winnow_edge /usr/local/bin/
COPY --from=build /out/lib/libonnxruntime.so.1 /usr/local/lib/
COPY models/winnow_yolo11n_int8.onnx models/face_detection_yunet_2023mar_dynamic.onnx models/LICENSE-yunet /models/
# The plate model (open-image-models, downloaded with a pinned SHA-256 at build time; not in the repo).
COPY --from=build /out/models/ /models/
# The binary disables ONNX Runtime telemetry itself; this covers anything else in the image.
ENV ORT_DISABLE_TELEMETRY=1
RUN ldconfig && winnow_edge --version
USER winnow
ENTRYPOINT ["winnow_edge"]
