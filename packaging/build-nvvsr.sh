#!/usr/bin/env bash
# Builds NVIDIA RTX video super resolution for the AppImage: libnvvsr (dlopens NVIDIA's VFX SDK runtime at run time,
# links nothing of NVIDIA's), its VapourSynth plugin (with packaging/nvvsr-quality.patch) and nvvsr_bench, which the
# player runs once as the check that the GPU, driver and downloaded runtime work. From
# Orneyfish/nvidia-video-super-resolution-linux at a pinned commit, built against the VapourSynth headers of
# packaging/build-deps.sh. NVIDIA's runtime itself is not bundled: the player
# downloads it on first use (src/core/SuperRes.cpp)
#
# Environment:
#   MITEMITE_DEPS_PREFIX   prefix from packaging/build-deps.sh (VapourSynth headers)
#   MITEMITE_NVVSR_DIR     output directory (default build/nvvsr): libnvvsr.so.0, libvsnvvsr.so, nvvsr_bench
#   MITEMITE_NVVSR_SRC     source and build tree (default build/nvvsr-src)
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd -- "${HERE}/.." && pwd)"
DEPS="${MITEMITE_DEPS_PREFIX:?set MITEMITE_DEPS_PREFIX to the prefix of packaging/build-deps.sh}"
OUT="${MITEMITE_NVVSR_DIR:-${ROOT}/build/nvvsr}"
SRC="${MITEMITE_NVVSR_SRC:-${ROOT}/build/nvvsr-src}"

NVVSR_REPO=https://github.com/Orneyfish/nvidia-video-super-resolution-linux
NVVSR_COMMIT=7c9845c465c09a1566b262c8ae0bb49eb9af45c9

die() { echo "error: $*" >&2; exit 1; }

[[ -f "${DEPS}/include/vapoursynth/VapourSynth4.h" ]] || die "no VapourSynth headers in ${DEPS}"
if [[ "$(git -C "${SRC}" rev-parse HEAD 2>/dev/null || true)" != "${NVVSR_COMMIT}" ]]; then
    rm -rf "${SRC}"
    git init -q "${SRC}"
    git -C "${SRC}" remote add origin "${NVVSR_REPO}"
    git -C "${SRC}" sparse-checkout set --no-cone /core/ /vapoursynth/
    git -C "${SRC}" fetch -q --depth 1 --filter=blob:none origin "${NVVSR_COMMIT}"
    git -C "${SRC}" checkout -q FETCH_HEAD
fi
[[ "$(git -C "${SRC}" rev-parse HEAD)" == "${NVVSR_COMMIT}" ]] || die "${NVVSR_REPO} is not at ${NVVSR_COMMIT}"
# the SDK's 1x modes (denoise, deblur, high bitrate: QualityLevel 8..19), which upstream does not pass through
git -C "${SRC}" checkout -q -- .
git -C "${SRC}" apply "${HERE}/nvvsr-quality.patch"

cmake -S "${SRC}/core" -B "${SRC}/build/core" -G Ninja -DCMAKE_BUILD_TYPE=Release -DNVVSR_BUILD_TESTS=ON
cmake --build "${SRC}/build/core" --target nvvsr nvvsr_bench
cmake -S "${SRC}/vapoursynth" -B "${SRC}/build/vs" -G Ninja -DCMAKE_BUILD_TYPE=Release -DNVVSR_VS_BUILD_TESTS=OFF \
    -DNVVSR_CORE_BUILD_DIR="${SRC}/build/core" -DCMAKE_PREFIX_PATH="${DEPS}"
cmake --build "${SRC}/build/vs"

mkdir -p "${OUT}"
cp -L "${SRC}/build/core/libnvvsr.so.0" "${SRC}/build/vs/libvsnvvsr.so" "${SRC}/build/core/nvvsr_bench" "${OUT}/"
mkdir -p "${OUT}/licenses"
printf 'nvvsr %s (%s), no license file in the repository at this commit\n' "${NVVSR_COMMIT}" "${NVVSR_REPO}" \
    > "${OUT}/licenses/SOURCE"
cp "${SRC}/core/third_party/maxine/LICENSE" "${OUT}/licenses/maxine-headers-LICENSE"
echo "done: ${OUT}"
ls -l "${OUT}"
