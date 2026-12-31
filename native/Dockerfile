FROM debian:trixie-slim AS build
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    cmake ninja-build pkg-config g++ libarchive-dev libssl-dev libsqlite3-dev \
    libprotobuf-dev nlohmann-json3-dev libcpp-httplib-dev zlib1g-dev \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY CMakeLists.txt LICENSE ./
COPY src/main/resources/protocol/diagnostic-descriptors.pb ./src/main/resources/protocol/
COPY native/ ./native/
ARG JOBS=2
RUN cmake -G Ninja -S . -B /build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
    && cmake --build /build --target astaps --parallel "${JOBS}" \
    && cmake --install /build --strip --prefix /dist

FROM debian:trixie-slim AS runtime
LABEL org.opencontainers.image.title="io.xiaohua.astaps" \
      org.opencontainers.image.source="https://github.com/estliorius/AstaPS" \
      org.opencontainers.image.licenses="GPL-3.0"
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    libcpp-httplib0.18 libprotobuf32t64 libarchive13t64 libsqlite3-0 libssl3t64 libstdc++6 curl \
    && rm -rf /var/lib/apt/lists/* \
    && install -d -o 10001 -g 10001 -m 0700 /var/lib/astaps
COPY --from=build /dist/ /usr/local/
COPY --chown=10001:10001 --chmod=0600 native/examples/container.json /var/lib/astaps/config.json
WORKDIR /var/lib/astaps
USER 10001:10001
EXPOSE 8088/tcp 22101/tcp
ENTRYPOINT ["/usr/local/bin/astaps"]
CMD ["serve"]
