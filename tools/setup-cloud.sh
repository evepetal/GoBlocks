#!/usr/bin/env bash
# Installs everything a fresh Ubuntu or Debian container needs to build
# GoBlocks with the editor window and run every test, including the ones
# that draw on the GPU (they use Mesa's software Vulkan driver, lavapipe).
#
# Run it once in a new cloud container or a new machine:
#
#     bash tools/setup-cloud.sh
#
# It only runs apt-get, so you can also copy the package list below and
# install it by hand. Running it again is harmless: apt skips packages that
# are already installed. On Arch Linux, docs/ci-runner.md lists the pacman
# packages instead.
set -euo pipefail

if ! command -v apt-get > /dev/null; then
    echo "setup-cloud.sh: this script needs apt-get (Ubuntu or Debian)." >&2
    exit 1
fi

# Use sudo only when we are not already root (cloud containers run as root).
SUDO=""
if [ "$(id -u)" -ne 0 ]; then
    SUDO="sudo"
fi

packages=(
    # Compiler and build tools. CMake must be 3.28 or newer (Ubuntu 24.04).
    build-essential cmake ninja-build python3
    mold                # faster linker, used with -DGOBLOCKS_USE_MOLD=ON
    ccache              # caches compiled files between rebuilds
    glslang-tools       # glslangValidator compiles the shaders

    # X11 headers. SDL loads the X11 libraries at run time, but needs their
    # headers at build time to include X11 support at all.
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev
    libxss-dev libxtst-dev libxfixes-dev libxkbcommon-dev

    # Wayland headers, for the same reason.
    libwayland-dev wayland-protocols libegl-dev libdrm-dev libgbm-dev

    # Other things SDL looks for: sound, D-Bus (screensaver, IME), udev
    # (game controllers).
    libpulse-dev libdbus-1-dev libudev-dev

    # Vulkan: the loader and headers, plus Mesa's drivers. lavapipe (the
    # software driver in mesa-vulkan-drivers) lets the render and
    # editor_headless tests run in a container that has no GPU.
    libvulkan-dev mesa-vulkan-drivers vulkan-tools
)

echo "setup-cloud.sh: installing ${#packages[@]} packages with apt-get"
export DEBIAN_FRONTEND=noninteractive
$SUDO apt-get update -q
$SUDO apt-get install -y -q --no-install-recommends "${packages[@]}"

# Show that lavapipe is visible, so a missing GPU driver is obvious now
# rather than as a skipped test later.
if vulkaninfo --summary 2> /dev/null | grep -q -i llvmpipe; then
    echo "setup-cloud.sh: Vulkan works (software driver lavapipe found)."
else
    echo "setup-cloud.sh: warning: vulkaninfo did not list lavapipe;" \
         "the GPU tests will be skipped." >&2
fi

echo "setup-cloud.sh: done. Build with:"
echo "    cmake -S . -B build -G Ninja -DGOBLOCKS_USE_MOLD=ON"
echo "    cmake --build build && ctest --test-dir build --output-on-failure"
