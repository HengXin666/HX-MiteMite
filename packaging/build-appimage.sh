#!/usr/bin/env bash
# Builds dist/HX-MiteMite-<version>-<arch>.AppImage, dist/SHA256SUMS and dist/hx-appimage-install.sh (HX-UI-Qt's
# installer; dist/ is then a release directory): hx-mitemite (Release) with its Qt deployed by
# linuxdeploy + linuxdeploy-plugin-qt (Quick, Dialogs, wayland/xcb/offscreen platforms), the wayland shell and EGL
# integrations copied by hand, libmpv and libvips with their runtime libraries, the libvips loader modules (HEIF,
# JPEG XL) and the libheif decoder plugins they need, packed by appimagetool. With MITEMITE_DEPS_PREFIX (the output of
# packaging/build-deps.sh) hx-mitemite is built against that libmpv instead of the system's, and the 补帧 stack comes
# along: VapourSynth, its Python module and the Python stdlib it runs on, the RIFE plugin and its models.
# Tools are pinned and sha256-checked (same releases as HX-Hako's gui/packaging/build-appimage.sh and HX-Island).
#
# Environment:
#   MITEMITE_APPIMAGE_ARCH   x86_64 (default, the released asset) or aarch64 (local experiments only)
#   MITEMITE_EXPECT_VERSION  fail unless project(VERSION) in CMakeLists.txt equals this (CI: from the tag)
#   MITEMITE_RELEASE, MITEMITE_COMMIT, MITEMITE_BUILD_DATE  what the build reports as its version (0.1.0-r21), commit and
#                        date (cmake/BuildInfo.cmake; CI passes the Release's; default: from git)
#   BUILD_DIR, DIST_DIR  default build/appimage and dist
#   MITEMITE_APPIMAGE_TOOLS  cache dir for the downloaded tools (default $BUILD_DIR/tools)
#   QMAKE                qmake of the Qt to deploy (default: $QT_ROOT_DIR/bin/qmake, qmake6 or qmake)
#   MITEMITE_APPDIR_ONLY=1   stop after the AppDir is deployed and checked (no appimagetool)
#   MITEMITE_DEPS_PREFIX     prefix from packaging/build-deps.sh: libmpv with VapourSynth, VapourSynth, RIFE (CI sets it;
#                        without it the AppImage has the system libmpv and no 补帧)
#   MITEMITE_NVVSR_DIR       output of packaging/build-nvvsr.sh (NVIDIA RTX VSR plugin and its check; needs the deps)
#   HXUI_GIT             HX-UI-Qt git URL (default: derived from origin by CMake)
#   FETCHCONTENT_SOURCE_DIR_HXUIQT  build against a local HX-UI-Qt checkout
# shellcheck disable=SC2034,SC2016  # pins are read through pick(); '$ORIGIN' is for patchelf, not the shell
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd -- "${HERE}/.." && pwd)"

LINUXDEPLOY_VERSION=1-alpha-20251107-1
LINUXDEPLOY_SHA256_x86_64=c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d
LINUXDEPLOY_SHA256_aarch64=620095110d693282b8ebeb244a95b5e911cf8f65f76c88b4b47d16ae6346fcff
LINUXDEPLOY_QT_VERSION=1-alpha-20250213-1
LINUXDEPLOY_QT_SHA256_x86_64=15106be885c1c48a021198e7e1e9a48ce9d02a86dd0a1848f00bdbf3c1c92724
LINUXDEPLOY_QT_SHA256_aarch64=bf1c24aff6d749b5cf423afad6f15abd4440f81dec1aab95706b25f6667cdcf1
APPIMAGETOOL_VERSION=1.9.1
APPIMAGETOOL_SHA256_x86_64=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0
APPIMAGETOOL_SHA256_aarch64=f0837e7448a0c1e4e650a93bb3e85802546e60654ef287576f46c71c126a9158

# libva and its drivers come from the host: a bundled libva cannot load the host's newer VA-API drivers, which
# would turn hardware decoding off. Every other library mpv and libvips link is bundled
EXCLUDE_LIBS=(libva.so.2 libva-drm.so.2 libva-x11.so.2 libva-wayland.so.2)
# the Vulkan loader must be the host's, so it finds the host's GPU drivers (RIFE runs on ncnn's Vulkan backend)
EXCLUDE_LIBS+=(libvulkan.so.1)
# stdlib parts a filter script never imports; _tkinter would drag Tk in
SKIP_PYTHON='(test|idlelib|tkinter|turtledemo|ensurepip|lib2to3|pydoc_data|site-packages|dist-packages|config-[^/]*|__pycache__)'
# vips modules not worth their dependencies: ImageMagick, OpenSlide, Poppler
SKIP_VIPS_MODULES='vips-(magick|openslide|poppler)'
# libheif plugins that decode (HEVC, AV1); encoders are not needed by a viewer
HEIF_DECODER_PLUGINS='libheif-(libde265|dav1d|aomdec)\.so'

ARCH="${MITEMITE_APPIMAGE_ARCH:-x86_64}"
case "${ARCH}" in x86_64 | aarch64) ;; *) echo "unsupported MITEMITE_APPIMAGE_ARCH=${ARCH}" >&2; exit 2 ;; esac
BUILD_DIR="${BUILD_DIR:-${ROOT}/build/appimage}"
DIST_DIR="${DIST_DIR:-${ROOT}/dist}"
TOOLS="${MITEMITE_APPIMAGE_TOOLS:-${BUILD_DIR}/tools}"
APPDIR="${BUILD_DIR}/AppDir"

log() { printf '\033[1m==> %s\033[0m\n' "$*"; }
die() { echo "error: $*" >&2; exit 1; }
pick() { local name="$1_${ARCH}"; printf '%s' "${!name}"; }

VERSION="$(sed -nE 's/^project\(hx-mitemite VERSION ([0-9]+\.[0-9]+\.[0-9]+[^ )]*).*/\1/p' "${ROOT}/CMakeLists.txt")"
[[ -n "${VERSION}" ]] || die "could not read project(VERSION) from CMakeLists.txt"
if [[ -n "${MITEMITE_EXPECT_VERSION:-}" && "${MITEMITE_EXPECT_VERSION}" != "${VERSION}" ]]; then
    die "version mismatch: expected ${MITEMITE_EXPECT_VERSION}, CMakeLists.txt says ${VERSION}"
fi
OUTPUT_NAME="HX-MiteMite-${VERSION}-${ARCH}.AppImage"

# fetch <url> <sha256> <dest>: download once into the tools cache, always verify
fetch() {
    local url="$1" sum="$2" dest="$3"
    if [[ ! -f "${dest}" ]] || ! echo "${sum}  ${dest}" | sha256sum -c --status; then
        log "download ${url}"
        curl --fail --silent --show-error --location --retry 3 --output "${dest}.tmp" "${url}"
        mv "${dest}.tmp" "${dest}"
    fi
    echo "${sum}  ${dest}" | sha256sum -c --quiet || die "sha256 mismatch for ${url}"
}

find_qmake() {
    if [[ -n "${QMAKE:-}" ]]; then printf '%s' "${QMAKE}"; return; fi
    if [[ -n "${QT_ROOT_DIR:-}" && -x "${QT_ROOT_DIR}/bin/qmake" ]]; then printf '%s' "${QT_ROOT_DIR}/bin/qmake"; return; fi
    command -v qmake6 || command -v qmake || die "no qmake found; set QMAKE or QT_ROOT_DIR"
}

# Loader modules are dlopened, so linuxdeploy cannot see them: copy them where AppRun points libvips and libheif
# (VIPSHOME, LIBHEIF_PLUGIN_PATH) and let linuxdeploy deploy their dependencies (--deploy-deps-only). With VIPSHOME
# set, libvips looks in $VIPSHOME/<last part of its build libdir>/vips-modules-X.Y, which on Debian and Ubuntu is
# usr/x86_64-linux-gnu, not usr/lib
stage_loader_modules() {
    local libdir vips_ver vips_src vips_dest heif_src f
    libdir="$(pkg-config --variable=libdir vips)"
    vips_ver="$(pkg-config --modversion vips | cut -d. -f1,2)"
    vips_src="${libdir}/vips-modules-${vips_ver}"
    vips_dest="${APPDIR}/usr/$(basename "${libdir}")/vips-modules-${vips_ver}"
    if [[ -d "${vips_src}" ]]; then
        mkdir -p "${vips_dest}"
        for f in "${vips_src}"/*.so; do
            if [[ ! "$(basename "${f}")" =~ ${SKIP_VIPS_MODULES} ]]; then cp -L "${f}" "${vips_dest}/"; fi
        done
    else
        echo "note: no ${vips_src}; libvips has its loaders built in" >&2
    fi
    heif_src="$(pkg-config --variable=libheif_plugin_directory libheif 2>/dev/null || true)"
    [[ -d "${heif_src}" ]] || heif_src="${libdir}/libheif/plugins"
    if [[ -d "${heif_src}" ]]; then
        mkdir -p "${APPDIR}/usr/lib/libheif/plugins"
        for f in "${heif_src}"/*.so; do
            if [[ "$(basename "${f}")" =~ ${HEIF_DECODER_PLUGINS} ]]; then cp -L "${f}" "${APPDIR}/usr/lib/libheif/plugins/"; fi
        done
    fi
}

# 补帧: the RIFE plugin and its models, VapourSynth's Python module and the stdlib of the Python libvsscript links
# (hx-mitemite points Python at usr/ itself, see src/core/Interpolation.cpp). The module goes to lib-dynload, which is
# on sys.path without site; linuxdeploy deploys what the plugin and the stdlib's extension modules link
stage_interpolation() {
    local deps="$1" pyver pylib d m
    pyver="$(/usr/bin/python3 -c 'import sys; print(f"{sys.version_info[0]}.{sys.version_info[1]}")')"
    pylib="/usr/lib/python${pyver}"
    compgen -G "${deps}/lib/python${pyver}/site-packages/vapoursynth*.so" >/dev/null \
        || die "VapourSynth in ${deps} was not built for Python ${pyver}"
    mkdir -p "${APPDIR}/usr/lib/vapoursynth" "${APPDIR}/usr/share/hx-mitemite/vs/models" "${APPDIR}/usr/share/hx-mitemite/licenses"
    cp -L "${deps}/lib/vapoursynth/librife.so" "${APPDIR}/usr/lib/vapoursynth/"
    for m in "${deps}"/lib/vapoursynth/models/*/; do cp -r "${m}" "${APPDIR}/usr/share/hx-mitemite/vs/models/"; done
    (cd /usr/lib && find "python${pyver}" \( -type f -o -type l \) -print) \
        | grep -Ev "^python${pyver}/(${SKIP_PYTHON})(/|$)|/__pycache__/|/_tkinter|^python${pyver}/sitecustomize\.py$" \
        | tar -C /usr/lib -cf - -T - | tar -C "${APPDIR}/usr/lib" -xf -
    [[ -f "${APPDIR}/usr/lib/python${pyver}/os.py" ]] || die "the Python stdlib was not copied from ${pylib}"
    cp -L "${deps}"/lib/python"${pyver}"/site-packages/vapoursynth*.so "${APPDIR}/usr/lib/python${pyver}/lib-dynload/"
    cp -r "${deps}/share/licenses/." "${APPDIR}/usr/share/hx-mitemite/licenses/"
    for d in "/usr/share/doc/libpython${pyver}-stdlib" "/usr/share/doc/libpython${pyver}-minimal"; do
        if [[ -f "${d}/copyright" ]]; then mkdir -p "${APPDIR}/usr/share/hx-mitemite/licenses/python"; cp "${d}/copyright" "${APPDIR}/usr/share/hx-mitemite/licenses/python/"; break; fi
    done
    cp "${deps}/share/mitemite-deps.txt" "${APPDIR}/usr/share/hx-mitemite/"
}

# RTX VSR: the plugin beside RIFE, libnvvsr in usr/lib (the plugin's rpath becomes $ORIGIN/..), and nvvsr_bench, which
# the player runs once as its check. NVIDIA's runtime is downloaded by the player, never bundled
stage_superres() {
    local dir="$1"
    cp -L "${dir}/libvsnvvsr.so" "${APPDIR}/usr/lib/vapoursynth/"
    cp -L "${dir}/libnvvsr.so.0" "${APPDIR}/usr/lib/"
    install -D -m 0755 "${dir}/nvvsr_bench" "${APPDIR}/usr/libexec/hx-mitemite/nvvsr_bench"
    patchelf --set-rpath '$ORIGIN/../../lib' "${APPDIR}/usr/libexec/hx-mitemite/nvvsr_bench"
    mkdir -p "${APPDIR}/usr/share/hx-mitemite/licenses/nvvsr"
    cp -r "${dir}/licenses/." "${APPDIR}/usr/share/hx-mitemite/licenses/nvvsr/"
}

# Wayland needs xdg-shell and the EGL client integration (mpv renders through OpenGL), which linuxdeploy-plugin-qt
# does not deploy (as in HX-Hako and HX-Island)
deploy_wayland_integrations() {
    local plugdir="$1" qtlibs="$2" dir lib
    compgen -G "${APPDIR}/usr/plugins/platforms/libqwayland*.so" >/dev/null || die "no wayland platform plugin was deployed"
    for dir in wayland-shell-integration wayland-graphics-integration-client wayland-decoration-client; do
        [[ -d "${plugdir}/${dir}" ]] || continue
        mkdir -p "${APPDIR}/usr/plugins/${dir}"
        cp -L "${plugdir}/${dir}"/*.so "${APPDIR}/usr/plugins/${dir}/"
        patchelf --set-rpath '$ORIGIN/../../lib' "${APPDIR}/usr/plugins/${dir}"/*.so
    done
    for lib in libQt6WaylandEglClientHwIntegration.so.6 libQt6WlShellIntegration.so.6; do
        [[ -e "${qtlibs}/${lib}" && ! -e "${APPDIR}/usr/lib/${lib}" ]] || continue
        cp -L "${qtlibs}/${lib}" "${APPDIR}/usr/lib/"
        patchelf --set-rpath '$ORIGIN' "${APPDIR}/usr/lib/${lib}"
    done
}

# Every ELF resolves its libraries inside the AppDir through rpath (no LD_LIBRARY_PATH), except glibc, GL and the
# rest of linuxdeploy's excludelist and EXCLUDE_LIBS; Qt plugins and QML are where qt.conf points
verify_appdir() {
    local f missing=0 out bad
    log "check AppDir"
    for f in usr/bin/hx-mitemite usr/bin/qt.conf usr/lib/libmpv.so.2 usr/lib/libvips.so.42 usr/lib/libQt6Quick.so.6 \
        usr/lib/libQt6WaylandClient.so.6 usr/plugins/platforms/libqoffscreen.so usr/plugins/platforms/libqxcb.so \
        usr/plugins/wayland-shell-integration/libxdg-shell.so usr/plugins/wayland-graphics-integration-client \
        usr/qml/QtQuick/Dialogs usr/qml/QtQuick/Layouts usr/share/applications/hx-mitemite.desktop \
        usr/share/icons/hicolor/scalable/apps/hx-mitemite.svg usr/share/hx-mitemite/shaders/Anime4K_Upscale_CNN_x2_M.glsl \
        usr/share/hx-mitemite/shaders/ArtCNN_C4F16_DS.glsl usr/share/hx-mitemite/shaders/Anime4K_Restore_CNN_VL.glsl \
        usr/share/hx-mitemite/vs/interpolate.vpy usr/share/hx-mitemite/vs/span.vpy \
        usr/share/hx-mitemite/sofa/sadie2-d1-horizontal.sofa \
        usr/share/hx/hx-appimage-install.sh; do
        if [[ ! -e "${APPDIR}/${f}" ]]; then echo "missing: ${f}" >&2; missing=1; fi
    done
    if [[ -n "${MITEMITE_DEPS_PREFIX:-}" ]]; then
        for f in usr/lib/libvapoursynth-script.so.0 usr/lib/libvapoursynth.so usr/lib/vapoursynth/librife.so \
            usr/share/hx-mitemite/vs/models/rife-v4.6_ensembleFalse/flownet.bin \
            usr/share/hx-mitemite/vs/models/rife-v4.25-lite_ensembleFalse/flownet.bin usr/share/hx-mitemite/licenses/mpv; do
            if [[ ! -e "${APPDIR}/${f}" ]]; then echo "missing: ${f}" >&2; missing=1; fi
        done
        if [[ -n "${MITEMITE_NVVSR_DIR:-}" ]]; then
            for f in usr/lib/vapoursynth/libvsnvvsr.so usr/lib/libnvvsr.so.0 usr/libexec/hx-mitemite/nvvsr_bench \
                usr/share/hx-mitemite/vs/superres.vpy; do
                if [[ ! -e "${APPDIR}/${f}" ]]; then echo "missing: ${f}" >&2; missing=1; fi
            done
            out="$(env -u LD_LIBRARY_PATH ldd "${APPDIR}/usr/lib/vapoursynth/libvsnvvsr.so" "${APPDIR}/usr/libexec/hx-mitemite/nvvsr_bench")"
            grep -c "libnvvsr.so.0 => ${APPDIR}/" <<<"${out}" | grep -qx 2 \
                || { echo "the VSR plugin or its check does not link the bundled libnvvsr:" >&2; echo "${out}" >&2; missing=1; }
        fi
        compgen -G "${APPDIR}/usr/lib/libpython3*.so*" >/dev/null || { echo "missing: usr/lib/libpython3*.so" >&2; missing=1; }
        compgen -G "${APPDIR}/usr/lib/python3*/lib-dynload/vapoursynth*.so" >/dev/null \
            || { echo "missing: usr/lib/python3*/lib-dynload/vapoursynth*.so" >&2; missing=1; }
        out="$(env -u LD_LIBRARY_PATH ldd "${APPDIR}/usr/lib/libmpv.so.2")"
        grep -q "libvapoursynth-script.so.0 => ${APPDIR}/" <<<"${out}" \
            || { echo "the bundled libmpv does not link the bundled VSScript:" >&2; echo "${out}" >&2; missing=1; }
    fi
    compgen -G "${APPDIR}/usr/plugins/platforms/libqwayland*.so" >/dev/null \
        || { echo "missing: usr/plugins/platforms/libqwayland*.so" >&2; missing=1; }
    bad="$(grep -cE '^(Plugins|Qml2Imports|QmlImports)' "${APPDIR}/usr/bin/qt.conf" || true)"
    [[ "${bad}" -ge 2 ]] || { echo "qt.conf does not name Plugins and QML imports:" >&2; cat "${APPDIR}/usr/bin/qt.conf" >&2; missing=1; }
    if grep -nE 'LD_LIBRARY_PATH|QT_PLUGIN_PATH|QML2?_IMPORT_PATH|QT_QPA_PLATFORM' "${APPDIR}/AppRun" >&2; then
        echo "AppRun must not export library or Qt paths: the processes hx-mitemite starts inherit them" >&2; missing=1
    fi
    while IFS= read -r -d '' f; do
        file -b "${f}" | grep -q '^ELF' || continue
        out="$(env -u LD_LIBRARY_PATH ldd "${f}" 2>&1 || true)"
        if grep -q 'not found' <<<"${out}"; then
            echo "unresolved in ${f#"${APPDIR}"/}:" >&2; grep 'not found' <<<"${out}" >&2; missing=1
        fi
        bad="$(grep -E 'lib(Qt6|icu|mpv|vips|av[a-z]+|sw[a-z]+|heif|ass|placebo|vapoursynth|python3|mysofa)[^ ]* => ' <<<"${out}" | grep -v -F "${APPDIR}/" || true)"
        if [[ -n "${bad}" ]]; then echo "resolves outside the AppDir in ${f#"${APPDIR}"/}:" >&2; echo "${bad}" >&2; missing=1; fi
    done < <(find "${APPDIR}/usr" -type f \( -name '*.so*' -o -path '*/usr/bin/*' \) -print0)
    [[ "${missing}" -eq 0 ]] || die "AppDir check failed"
    echo "AppDir ok: $(find "${APPDIR}/usr/lib" -name '*.so*' | wc -l) libs, $(find "${APPDIR}/usr/plugins" -name '*.so' | wc -l) plugins, $(du -sh "${APPDIR}" | cut -f1)"
}

main() {
    mkdir -p "${BUILD_DIR}" "${DIST_DIR}" "${TOOLS}"
    rm -rf "${APPDIR}"

    log "linuxdeploy ${LINUXDEPLOY_VERSION}, plugin-qt ${LINUXDEPLOY_QT_VERSION}, appimagetool ${APPIMAGETOOL_VERSION}"
    local ld="${TOOLS}/linuxdeploy-${ARCH}.AppImage" ldqt="${TOOLS}/linuxdeploy-plugin-qt-${ARCH}.AppImage"
    local ait="${TOOLS}/appimagetool-${ARCH}.AppImage"
    fetch "https://github.com/linuxdeploy/linuxdeploy/releases/download/${LINUXDEPLOY_VERSION}/linuxdeploy-${ARCH}.AppImage" \
        "$(pick LINUXDEPLOY_SHA256)" "${ld}"
    fetch "https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/${LINUXDEPLOY_QT_VERSION}/linuxdeploy-plugin-qt-${ARCH}.AppImage" \
        "$(pick LINUXDEPLOY_QT_SHA256)" "${ldqt}"
    fetch "https://github.com/AppImage/appimagetool/releases/download/${APPIMAGETOOL_VERSION}/appimagetool-${ARCH}.AppImage" \
        "$(pick APPIMAGETOOL_SHA256)" "${ait}"
    chmod +x "${ld}" "${ldqt}" "${ait}"

    local qmake qt_prefix qt_libs plugdir
    qmake="$(find_qmake)"
    qt_prefix="$("${qmake}" -query QT_INSTALL_PREFIX)"
    qt_libs="$("${qmake}" -query QT_INSTALL_LIBS)"
    plugdir="$("${qmake}" -query QT_INSTALL_PLUGINS)"

    local deps="${MITEMITE_DEPS_PREFIX:-}"
    if [[ -n "${deps}" ]]; then
        [[ -f "${deps}/lib/pkgconfig/mpv.pc" ]] || die "MITEMITE_DEPS_PREFIX=${deps} has no libmpv; run packaging/build-deps.sh"
        # pkg-config finds that libmpv first; the linker and linuxdeploy find VSScript and libvapoursynth beside it
        export PKG_CONFIG_PATH="${deps}/lib/pkgconfig${PKG_CONFIG_PATH:+:${PKG_CONFIG_PATH}}"
        export LD_LIBRARY_PATH="${deps}/lib${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}"
    fi

    log "hx-mitemite ${VERSION} (Release) against Qt $("${qmake}" -query QT_VERSION), libmpv $(pkg-config --modversion mpv)"
    cmake -S "${ROOT}" -B "${BUILD_DIR}/qt" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
        -DCMAKE_PREFIX_PATH="${qt_prefix}" -DMITEMITE_BUILD_TESTS=OFF -DMITEMITE_BUILD_BENCH=OFF \
        -DMITEMITE_RELEASE="${MITEMITE_RELEASE:-}" -DMITEMITE_COMMIT="${MITEMITE_COMMIT:-}" \
        -DMITEMITE_BUILD_DATE="${MITEMITE_BUILD_DATE:-}" \
        ${HXUI_GIT:+-DHXUI_GIT="${HXUI_GIT}"} \
        ${FETCHCONTENT_SOURCE_DIR_HXUIQT:+-DFETCHCONTENT_SOURCE_DIR_HXUIQT="${FETCHCONTENT_SOURCE_DIR_HXUIQT}"}
    cmake --build "${BUILD_DIR}/qt"
    DESTDIR="${APPDIR}" cmake --install "${BUILD_DIR}/qt"
    stage_loader_modules
    if [[ -n "${deps}" ]]; then stage_interpolation "${deps}"; fi
    if [[ -n "${deps}" && -n "${MITEMITE_NVVSR_DIR:-}" ]]; then stage_superres "${MITEMITE_NVVSR_DIR}"; fi

    log "linuxdeploy (Qt plugins, QML from qml/ and HX-UI-Qt, mpv and vips dependencies)"
    local platforms="" hxui_qml args=() d lib
    # Qt 6.10 merged wayland-egl and wayland-generic into libqwayland.so
    for p in libqwayland.so libqwayland-egl.so libqwayland-generic.so libqxcb.so libqoffscreen.so; do
        if [[ -f "${plugdir}/platforms/${p}" ]]; then platforms="${platforms:+${platforms};}${p}"; fi
    done
    for lib in "${EXCLUDE_LIBS[@]}"; do args+=(--exclude-library "${lib}"); done
    for d in "${APPDIR}"/usr/*/vips-modules-* "${APPDIR}/usr/lib/libheif/plugins" "${APPDIR}/usr/lib/vapoursynth" \
        "${APPDIR}"/usr/lib/python3*/lib-dynload; do
        if [[ -d "${d}" ]]; then args+=(--deploy-deps-only "${d}"); fi
    done
    hxui_qml="${FETCHCONTENT_SOURCE_DIR_HXUIQT:-${BUILD_DIR}/qt/_deps/hxuiqt-src}/src/qml"
    (
        cd "${BUILD_DIR}"
        export APPIMAGE_EXTRACT_AND_RUN=1 # CI runners have no FUSE
        export ARCH VERSION QMAKE="${qmake}"
        # HX-UI-Qt is linked statically; scan its QML too so the Qt modules it imports get deployed
        export QML_SOURCES_PATHS="${ROOT}/qml:${hxui_qml}"
        export EXTRA_PLATFORM_PLUGINS="${platforms}"
        export LD_LIBRARY_PATH="${qt_libs}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}"
        export PATH="${TOOLS}:${PATH}"
        ln -sf "${ldqt}" "${TOOLS}/linuxdeploy-plugin-qt"
        "${ld}" --appdir "${APPDIR}" \
            --executable "${APPDIR}/usr/bin/hx-mitemite" \
            --desktop-file "${APPDIR}/usr/share/applications/hx-mitemite.desktop" \
            --icon-file "${ROOT}/packaging/hx-mitemite.svg" \
            --custom-apprun "${HERE}/AppRun" \
            "${args[@]}" \
            --plugin qt
    )
    for d in "${APPDIR}"/usr/*/vips-modules-*; do
        if compgen -G "${d}/*.so" >/dev/null; then patchelf --set-rpath '$ORIGIN/../../lib' "${d}"/*.so; fi
    done
    d="${APPDIR}/usr/lib/libheif/plugins"
    if compgen -G "${d}/*.so" >/dev/null; then patchelf --set-rpath '$ORIGIN/../..' "${d}"/*.so; fi
    d="${APPDIR}/usr/lib/vapoursynth"
    if compgen -G "${d}/*.so" >/dev/null; then patchelf --set-rpath '$ORIGIN/..' "${d}"/*.so; fi
    for d in "${APPDIR}"/usr/lib/python3*/lib-dynload; do
        if compgen -G "${d}/*.so" >/dev/null; then patchelf --set-rpath '$ORIGIN/../..' "${d}"/*.so; fi
    done
    deploy_wayland_integrations "${plugdir}" "${qt_libs}"
    if command -v rsvg-convert >/dev/null; then
        # AppImage thumbnails (.DirIcon) and some launchers want a PNG
        mkdir -p "${APPDIR}/usr/share/icons/hicolor/256x256/apps"
        rsvg-convert -w 256 -h 256 "${ROOT}/packaging/hx-mitemite.svg" -o "${APPDIR}/usr/share/icons/hicolor/256x256/apps/hx-mitemite.png"
        rm -f "${APPDIR}/.DirIcon"
        cp "${APPDIR}/usr/share/icons/hicolor/256x256/apps/hx-mitemite.png" "${APPDIR}/.DirIcon"
    fi
    echo "hx-mitemite ${VERSION} $(git -C "${ROOT}" describe --always --dirty 2>/dev/null || echo unknown)" \
        > "${APPDIR}/usr/share/hx-mitemite-bundle.txt"
    verify_appdir

    if [[ "${MITEMITE_APPDIR_ONLY:-0}" == 1 ]]; then
        log "done (AppDir only): ${APPDIR}"
        return
    fi
    log "appimagetool -> ${OUTPUT_NAME}"
    APPIMAGE_EXTRACT_AND_RUN=1 ARCH="${ARCH}" "${ait}" --no-appstream "${APPDIR}" "${BUILD_DIR}/${OUTPUT_NAME}"
    mv -f "${BUILD_DIR}/${OUTPUT_NAME}" "${DIST_DIR}/${OUTPUT_NAME}"
    # dist/ is then a release directory packaging/update.sh installs from (MITEMITE_RELEASE_BASE=file://...)
    install -m 0755 "${APPDIR}/usr/share/hx/hx-appimage-install.sh" "${DIST_DIR}/hx-appimage-install.sh"
    (cd "${DIST_DIR}" && sha256sum "${OUTPUT_NAME}" hx-appimage-install.sh > SHA256SUMS)
    log "done: ${DIST_DIR}/${OUTPUT_NAME}"
    cat "${DIST_DIR}/SHA256SUMS"
}

main "$@"
