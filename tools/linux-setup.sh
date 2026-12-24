#!/bin/sh
# Installs what build.py needs in the Steam Runtime 4 SDK image, which is based
# on Debian 13: LLVM at the major version from toolchain.py, uv, and a software
# Vulkan device for the rendering check. CI runs this at the start of every job
# in that image. It also works in a development container from the same image.
set -eu

UV_VERSION=0.13.14

here=$(dirname "$0")
llvm=$(sed -n 's/^LLVM_MAJOR = \([0-9]*\)$/\1/p' "$here/toolchain.py")
[ -n "$llvm" ] || { echo "linux-setup: could not read LLVM_MAJOR from toolchain.py" >&2; exit 1; }

if [ "$(id -u)" -eq 0 ]; then sudo=; else sudo=sudo; fi

# Install LLVM from the LLVM project's package repository.
$sudo install -d /etc/apt/keyrings
curl -fsSL https://apt.llvm.org/llvm-snapshot.gpg.key | $sudo tee /etc/apt/keyrings/apt.llvm.org.asc >/dev/null
echo "deb [signed-by=/etc/apt/keyrings/apt.llvm.org.asc] https://apt.llvm.org/trixie/ llvm-toolchain-trixie-$llvm main" |
    $sudo tee /etc/apt/sources.list.d/apt.llvm.org.list >/dev/null
$sudo apt-get update
$sudo env DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    "clang-$llvm" "clang-tidy-$llvm" "clang-format-$llvm" "lld-$llvm" \
    "libc++-$llvm-dev" "libc++abi-$llvm-dev" "libclang-rt-$llvm-dev"

# Install Mesa's software Vulkan device and the validation layers, so that
# `build.py check` can draw frames without a graphics card.
$sudo env DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    mesa-vulkan-drivers vulkan-validationlayers

# Install uv, which supplies Python, Ninja and CMake at the versions in uv.lock.
curl -fsSL "https://github.com/astral-sh/uv/releases/download/$UV_VERSION/uv-$(uname -m)-unknown-linux-gnu.tar.gz" |
    $sudo tar -xz -C /usr/local/bin --strip-components=1

"/usr/lib/llvm-$llvm/bin/clang++" --version | head -n 1
uv --version
