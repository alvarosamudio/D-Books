ARG BASE_IMAGE=linuxdeepin/deepin:crimson
FROM ${BASE_IMAGE} AS builder

ENV DEBIAN_FRONTEND=noninteractive

WORKDIR /build

# Build dependencies are read from debian/control, so the CI always installs
# exactly what Build-Depends declares.
COPY debian/ /build/debian/
RUN apt-get update && \
    apt-get install -y --no-install-recommends build-essential dpkg-dev fakeroot && \
    apt-get build-dep -y --no-install-recommends ./ && \
    rm -rf /var/lib/apt/lists/*

COPY . /build

# -jauto: build with every core (arm64/riscv64/loong64 run under QEMU).
# noddebs: skip the -dbgsym package, which is not published.
RUN DEB_BUILD_OPTIONS="noddebs" dpkg-buildpackage -us -uc -b -jauto && \
    mkdir -p /output && \
    cp ../*.deb /output/

FROM scratch AS export
COPY --from=builder /output/ /
