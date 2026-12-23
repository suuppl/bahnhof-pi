# syntax=docker/dockerfile:1
#
# Bahnhofstafel container image (see docs/docker.md). Built on the Pi by
# compose straight from git, or for the Pi on an x86 machine (cross-compiled):
#
#   docker build -t bahnhofstafel https://github.com/suuppl/bahnhof-pi.git#<full-sha>
#   docker buildx build --platform linux/arm64 -t bahnhofstafel <same context>
#
# Stages:
#   plugins  empty by default; override with a named build context to compile
#            your own single-file plugins in (`--build-context plugins=./dir`)
#   sdk      Debian + build deps + sources + build tree. Runs on the BUILD
#            machine: same architecture → native build as before; building
#            linux/arm64 elsewhere → aarch64 cross compiler + Debian arm64
#            (multiarch) -dev packages, via aarch64-toolchain.cmake with the
#            container's / as sysroot. Only the runtime stage's apt step then
#            runs emulated (QEMU/binfmt, e.g. BuildKit's built-in emulator).
#   runtime  the image that runs on the Pi (default target)

ARG DEBIAN_RELEASE=bookworm

FROM scratch AS plugins

FROM --platform=$BUILDPLATFORM debian:${DEBIAN_RELEASE}-slim AS sdk
ARG TARGETARCH
ARG BUILDARCH
RUN set -e; \
    DEPS="libcurl4-openssl-dev libxml2-dev libcjson-dev libfreetype-dev"; \
    if [ "${TARGETARCH:-$BUILDARCH}" = "$BUILDARCH" ]; then \
        apt-get update; \
        apt-get install -y --no-install-recommends build-essential cmake $DEPS; \
    elif [ "$TARGETARCH" = arm64 ]; then \
        dpkg --add-architecture arm64; \
        apt-get update; \
        apt-get install -y --no-install-recommends crossbuild-essential-arm64 cmake \
            $(for d in $DEPS; do printf '%s:arm64 ' "$d"; done); \
    else \
        echo "unsupported cross target: $TARGETARCH (only arm64)" >&2; exit 1; \
    fi; \
    rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY . /src
COPY --from=plugins / /src/plugins/
RUN set -e; \
    CROSS=""; \
    if [ "${TARGETARCH:-$BUILDARCH}" != "$BUILDARCH" ]; then \
        CROSS="-DCMAKE_TOOLCHAIN_FILE=/src/aarch64-toolchain.cmake -DBAHNHOF_SYSROOT=/"; \
    fi; \
    cmake -S /src -B /build -DCMAKE_BUILD_TYPE=Release -DBAHNHOF_PLUGIN_DIR=/src/plugins $CROSS \
 && cmake --build /build -j"$(nproc)" \
 && mkdir -p /out/bin \
 && find /build -maxdepth 1 -type f -executable -exec cp {} /out/bin/ \; \
 && ls /out/bin

FROM debian:${DEBIAN_RELEASE}-slim AS runtime
RUN apt-get update \
 && apt-get install -y --no-install-recommends \
      libcurl4 libxml2 libcjson1 libfreetype6 \
      fonts-dejavu-core ca-certificates tzdata \
 && rm -rf /var/lib/apt/lists/*
COPY --from=sdk /out/bin/ /app/bin/
COPY fonts/ /app/fonts/
COPY THIRD_PARTY.md LICENSE /app/
COPY docker/entrypoint.sh /app/entrypoint.sh
# Settings: mount bahnhofstafel.conf and line_colors.json into /app,
# persist /app/cache (EVA + weather cache). IRIS times are German local time.
ENV APP_DIR=/app TZ=Europe/Berlin
VOLUME /app/cache
ENTRYPOINT ["/app/entrypoint.sh"]
