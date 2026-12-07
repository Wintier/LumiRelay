#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TOOLS_DIR="${ROOT_DIR}/build-tools"
BUILD_DIR="${ROOT_DIR}/build-appimage"
APPDIR="${BUILD_DIR}/AppDir"
DIST_DIR="${ROOT_DIR}/dist"

LINUXDEPLOY="${TOOLS_DIR}/linuxdeploy-x86_64.AppImage"
LINUXDEPLOY_QT="${TOOLS_DIR}/linuxdeploy-plugin-qt-x86_64.AppImage"
RUNTIME_BIN="${TOOLS_DIR}/runtime-x86_64"

mkdir -p "${TOOLS_DIR}"
if [[ ! -x "${LINUXDEPLOY}" ]]; then
    echo "Downloading linuxdeploy..."
    curl -fsSL -o "${LINUXDEPLOY}" \
        "https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage"
    chmod +x "${LINUXDEPLOY}"
fi
if [[ ! -x "${LINUXDEPLOY_QT}" ]]; then
    echo "Downloading linuxdeploy-plugin-qt..."
    curl -fsSL -o "${LINUXDEPLOY_QT}" \
        "https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-x86_64.AppImage"
    chmod +x "${LINUXDEPLOY_QT}"
fi
if [[ ! -f "${RUNTIME_BIN}" ]]; then
    echo "Downloading AppImage type2 runtime..."
    curl -fsSL -o "${RUNTIME_BIN}" \
        "https://github.com/AppImage/type2-runtime/releases/download/continuous/runtime-x86_64"
fi

# Locate Qt5 qmake
QMAKE_BIN=""
for cand in /usr/lib/qt5/bin/qmake /usr/lib/x86_64-linux-gnu/qt5/bin/qmake qmake-qt5 qmake; do
    if command -v "${cand}" >/dev/null 2>&1; then
        QMAKE_BIN="$(command -v "${cand}")"
        break
    elif [[ -x "${cand}" ]]; then
        QMAKE_BIN="${cand}"
        break
    fi
done
if [[ -z "${QMAKE_BIN}" ]]; then
    echo "Error: Qt5 qmake not found" >&2
    exit 1
fi
echo "Using QMAKE=${QMAKE_BIN}"

rm -rf "${APPDIR}"
mkdir -p "${BUILD_DIR}" "${DIST_DIR}"

cmake -S "${ROOT_DIR}" -B "${BUILD_DIR}" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr
cmake --build "${BUILD_DIR}" --target lumirelay
DESTDIR="${APPDIR}" cmake --install "${BUILD_DIR}"

# Ensure portable Exec=lumirelay inside the AppDir desktop entry and valid .DirIcon
sed -i 's|^Exec=.*|Exec=lumirelay|' "${APPDIR}/usr/share/applications/lumirelay.desktop"
cp "${APPDIR}/usr/share/icons/hicolor/256x256/apps/lumirelay.png" "${APPDIR}/lumirelay.png"
ln -sf lumirelay.png "${APPDIR}/.DirIcon"

export APPIMAGE_EXTRACT_AND_RUN=1
export QT_SELECT=qt5
export QMAKE="${QMAKE_BIN}"
export EXTRA_QT_PLUGINS="wayland-decoration-client;wayland-graphics-integration-client;wayland-shell-integration;imageformats;iconengines"
export EXTRA_PLATFORM_PLUGINS="libqwayland-generic.so;libqwayland-egl.so;libqoffscreen.so"
FINAL_OUTPUT="${DIST_DIR}/LumiRelay-x86_64.AppImage"
export LDAI_OUTPUT="${FINAL_OUTPUT}.tmp"
rm -f "${LDAI_OUTPUT}"
if [[ -f "${TOOLS_DIR}/runtime-x86_64" ]]; then
    export LDAI_RUNTIME_FILE="${TOOLS_DIR}/runtime-x86_64"
fi
export PATH="${TOOLS_DIR}:${PATH}"

cd "${DIST_DIR}"

# Pass 1: Deploy core Qt5 runtime & platform plugins (before KDE style pulls in libQt5Quick)
"${LINUXDEPLOY}" \
    --appdir "${APPDIR}" \
    --desktop-file "${APPDIR}/usr/share/applications/lumirelay.desktop" \
    --icon-file "${APPDIR}/usr/share/icons/hicolor/256x256/apps/lumirelay.png" \
    --plugin qt

# Pass 2: Bundle KDE Breeze style, KDE Plasma platform theme (reads user's Breeze Dark/Light
# color scheme & icons), GTK3 fallback theme, and SVG icon engine, deploy their deps, and package!
# Note: Plasma 6 distros (e.g. Debian 13) name Qt5 compat plugins breeze5.so / KDEPlasmaPlatformTheme5.so,
# while Plasma 5 distros (e.g. Ubuntu 24.04) name them breeze.so / KDEPlasmaPlatformTheme.so.
QT_PLUGINS_DIR="$("${QMAKE_BIN}" -query QT_INSTALL_PLUGINS)"
DEPLOY_DEPS_ARGS=()
FOUND_BREEZE=0
FOUND_KDE_THEME=0
for rel in \
    "styles/breeze5.so" \
    "styles/breeze.so" \
    "platformthemes/KDEPlasmaPlatformTheme5.so" \
    "platformthemes/KDEPlasmaPlatformTheme.so" \
    "platformthemes/libqgtk3.so" \
    "iconengines/libqsvgicon.so"; do
    if [[ -f "${QT_PLUGINS_DIR}/${rel}" ]]; then
        echo "Bundling Qt5 plugin: ${rel}"
        mkdir -p "${APPDIR}/usr/plugins/$(dirname "${rel}")"
        cp -L "${QT_PLUGINS_DIR}/${rel}" "${APPDIR}/usr/plugins/${rel}"
        DEPLOY_DEPS_ARGS+=(--deploy-deps-only "${APPDIR}/usr/plugins/${rel}")
        [[ "${rel}" == styles/breeze* ]] && FOUND_BREEZE=1
        [[ "${rel}" == platformthemes/KDEPlasmaPlatformTheme* ]] && FOUND_KDE_THEME=1
    fi
done
if [[ "${FOUND_BREEZE}" -eq 0 || "${FOUND_KDE_THEME}" -eq 0 ]]; then
    echo "Error: Missing KDE Breeze style (found=${FOUND_BREEZE}) or KDEPlasmaPlatformTheme (found=${FOUND_KDE_THEME}) in ${QT_PLUGINS_DIR}" >&2
    exit 1
fi

"${LINUXDEPLOY}" \
    --appdir "${APPDIR}" \
    --desktop-file "${APPDIR}/usr/share/applications/lumirelay.desktop" \
    --icon-file "${APPDIR}/usr/share/icons/hicolor/256x256/apps/lumirelay.png" \
    "${DEPLOY_DEPS_ARGS[@]}" \
    --output appimage

chmod +x "${LDAI_OUTPUT}"
mv -f "${LDAI_OUTPUT}" "${FINAL_OUTPUT}"
echo "Built AppImage: ${FINAL_OUTPUT}"
ls -lh "${FINAL_OUTPUT}"
