# Stage 1 - Build
FROM ubuntu:24.04 AS builder

ARG DEBIAN_FRONTEND=noninteractive
ARG MBELIB_BRANCH=ambe_tones

RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential \
    zlib1g-dev \
    cmake \
    git \
    ca-certificates \
    pkg-config \
    libpulse-dev \
    libsndfile1-dev \
    libfftw3-dev \
    liblapack-dev \
    libusb-1.0-0-dev \
    libncurses-dev \
    librtlsdr-dev \
    libcodec2-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src

# Build MBELib
RUN git clone --branch ${MBELIB_BRANCH} --depth 1 \
    https://github.com/lwvmobile/mbelib.git \
    && cmake -S mbelib -B mbelib/build \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_LIBDIR=lib \
    && cmake --build mbelib/build -j "$(nproc)" \
    && cmake --install mbelib/build \
    && ldconfig

# Build DSD-FME
WORKDIR /src/dsd-fme

COPY . .

ARG DSD_BUILD_REVISION
RUN cmake -DDSD_FILE_ROTATION=ON -DDSD_BUILD_REVISION="$DSD_BUILD_REVISION" -S . -B /tmp/dsd-build \
        -DCMAKE_BUILD_TYPE=Release \
    && cmake --build /tmp/dsd-build -j "$(nproc)" \
    && cmake --install /tmp/dsd-build

# Stage 2 - Runtime
FROM ubuntu:24.04

ARG DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
    tzdata \
    zlib1g \
    libpulse0 \
    libsndfile1 \
    libfftw3-double3 \
    liblapack3 \
    libusb-1.0-0 \
    libncursesw6 \
    librtlsdr2 \
    libcodec2-1.2 \
    libstdc++6 \
    rtl-sdr \
    socat \
    ca-certificates \
    && rm -rf /var/lib/apt/lists/*

COPY --from=builder /usr/local/bin/dsd-fme /usr/local/bin/
COPY --from=builder /usr/local/lib/libmbe.so* /usr/local/lib/
COPY --from=builder /src/dsd-fme/README.md /usr/local/share/doc/dsd-fme/README.md
COPY --from=builder /src/mbelib/README.md /usr/local/share/doc/mbelib/README.md

RUN ldconfig

ENV TERM=xterm-256color

WORKDIR /data

ENTRYPOINT ["/usr/local/bin/dsd-fme"]

CMD ["-h"]
