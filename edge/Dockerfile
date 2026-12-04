# Vehicle-side runtime image: the replay binary, FFmpeg 6.1 and ONNX Runtime 1.32.0 on Ubuntu 24.04.
# Build: docker build -t winnow-edge edge
FROM ubuntu:24.04 AS build
RUN apt-get update && apt-get install -y --no-install-recommends \
      cmake g++ make pkg-config ca-certificates \
      libavformat-dev libavcodec-dev libavutil-dev libswscale-dev \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY CMakeLists.txt ./
COPY include include
COPY src src
COPY apps apps
# The ONNX Runtime package is cached between builds (FetchContent checks its SHA-256 either way).
RUN --mount=type=cache,target=/deps \
    cmake -S . -B /build -DCMAKE_BUILD_TYPE=Release -DWINNOW_BUILD_TESTS=OFF -DFETCHCONTENT_BASE_DIR=/deps \
    && cmake --build /build -j"$(nproc)" \
    && install -D /build/winnow_edge /out/bin/winnow_edge \
    && install -D /build/ort/libonnxruntime.so.1 /out/lib/libonnxruntime.so.1

FROM ubuntu:24.04
RUN apt-get update && apt-get install -y --no-install-recommends \
      libavformat60 libavcodec60 libavutil58 libswscale7 \
    && rm -rf /var/lib/apt/lists/* && useradd -r -u 10001 winnow
COPY --from=build /out/bin/winnow_edge /usr/local/bin/
COPY --from=build /out/lib/libonnxruntime.so.1 /usr/local/lib/
COPY models/winnow_yolo11n_int8.onnx /models/
# The binary disables ONNX Runtime telemetry itself; this covers anything else in the image.
ENV ORT_DISABLE_TELEMETRY=1
RUN ldconfig && winnow_edge --version
USER winnow
ENTRYPOINT ["winnow_edge"]
