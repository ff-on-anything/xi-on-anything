# Steam Frame (linux/arm64) build and test container for xi-on-anything.
# Extends platforms/linux/Dockerfile with Khronos OpenXR headers/loader for
# in-process XR_KHR_vulkan_enable2 VR rendering.
FROM --platform=linux/arm64 ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates curl clang lld make cmake ninja-build pkg-config file patchelf \
    python3 python3-pip git \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxfixes-dev libxtst-dev \
    libxkbcommon-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev \
    libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev libibus-1.0-dev \
    libvulkan-dev mesa-vulkan-drivers vulkan-tools vulkan-validationlayers glslang-tools glslang-dev spirv-tools \
    libopenxr-dev libopenxr-loader1 \
    libsecret-1-dev xvfb \
 && rm -rf /var/lib/apt/lists/*

RUN pip3 install --break-system-packages capstone pefile

ARG SDL=3.4.16
RUN curl -fsSL https://github.com/libsdl-org/SDL/releases/download/release-$SDL/SDL3-$SDL.tar.gz | tar xz -C /tmp \
 && cmake -S /tmp/SDL3-$SDL -B /tmp/sdlb -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang \
      -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DSDL_VULKAN=ON \
 && cmake --build /tmp/sdlb && cmake --install /tmp/sdlb && rm -rf /tmp/SDL3-$SDL /tmp/sdlb && ldconfig

RUN git config --global --add safe.directory '*'

WORKDIR /src
