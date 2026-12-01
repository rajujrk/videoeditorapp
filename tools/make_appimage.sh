#!/usr/bin/env bash
# Builds build/appimage/TechieVideoEditor.AppImage on Linux using linuxdeploy + linuxdeploy-plugin-qt.
#
# Usage:
#   VCPKG_ROOT="$HOME/vcpkg" ./tools/make_appimage.sh
#   SKIP_BUILD=1 ./tools/make_appimage.sh   # reuse existing build/linux-release
set -euo pipefail

cd "$(dirname "$0")/.."
root="$PWD"

step() { printf '\n== %s\n' "$*"; }
fail() { printf 'make_appimage: %s\n' "$*" >&2; exit 1; }

[ -n "${VCPKG_ROOT:-}" ] || [ "${SKIP_BUILD:-0}" = "1" ] || fail "set VCPKG_ROOT (e.g. export VCPKG_ROOT=\$HOME/vcpkg)"

arch="$(uname -m)"
case "$arch" in
  x86_64|aarch64) ;;
  *) fail "unsupported Linux architecture for AppImage: $arch" ;;
esac

build="$root/build/linux-release"
tools_dir="$root/build/appimage-tools"
appdir="$root/build/AppDir"
out="$root/build/appimage"

if [ "${SKIP_BUILD:-0}" != "1" ]; then
  step "Configuring & building (linux-release)"
  if [ ! -f "$build/CMakeCache.txt" ]; then
    cmake_args=(--preset linux-release)
    [ -n "${QT_PREFIX:-}" ] && cmake_args+=(-DCMAKE_PREFIX_PATH="$QT_PREFIX")
    cmake "${cmake_args[@]}"
  fi
  cmake --build --preset linux-release
fi

bin="$build/app/TechieVideoEditor"
scan="$build/app/tve-pluginscan"
[ -x "$bin" ] || fail "built binary not found: $bin"

# Locate qmake6 for linuxdeploy-plugin-qt
qmake_bin="${QMAKE:-}"
if [ -z "$qmake_bin" ] && [ -n "${QT_PREFIX:-}" ] && [ -x "$QT_PREFIX/bin/qmake" ]; then
  qmake_bin="$QT_PREFIX/bin/qmake"
fi
if [ -z "$qmake_bin" ]; then
  qmake_bin="$(command -v qmake6 || command -v qmake || true)"
fi
[ -x "$qmake_bin" ] || fail "qmake6 not found. Install qt6-base-dev or set QMAKE=/path/to/qmake6."

# Download linuxdeploy + Qt plugin if not cached
mkdir -p "$tools_dir"
linuxdeploy="$tools_dir/linuxdeploy-${arch}.AppImage"
qt_plugin="$tools_dir/linuxdeploy-plugin-qt-${arch}.AppImage"

if [ ! -x "$linuxdeploy" ]; then
  step "Downloading linuxdeploy (${arch})"
  curl -fL "https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-${arch}.AppImage" -o "$linuxdeploy"
  chmod +x "$linuxdeploy"
fi
if [ ! -x "$qt_plugin" ]; then
  step "Downloading linuxdeploy-plugin-qt (${arch})"
  curl -fL "https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-${arch}.AppImage" -o "$qt_plugin"
  chmod +x "$qt_plugin"
fi

step "Staging AppDir"
rm -rf "$appdir"
mkdir -p \
  "$appdir/usr/bin" \
  "$appdir/usr/share/applications" \
  "$appdir/usr/share/icons/hicolor/256x256/apps" \
  "$appdir/usr/share/licenses/techievideoeditor" \
  "$out"

install -m 755 "$bin" "$appdir/usr/bin/TechieVideoEditor"
[ -x "$scan" ] && install -m 755 "$scan" "$appdir/usr/bin/tve-pluginscan"
cp "$root/licenses/"*.txt "$appdir/usr/share/licenses/techievideoeditor/" 2>/dev/null || true

icon_file="$appdir/usr/share/icons/hicolor/256x256/apps/techievideoeditor.png"
[ -f "$root/app/AppIcon.png" ] || fail "app/AppIcon.png missing"
install -m 644 "$root/app/AppIcon.png" "$icon_file"

desktop_file="$appdir/usr/share/applications/techievideoeditor.desktop"
cat > "$desktop_file" <<'EOF'
[Desktop Entry]
Type=Application
Name=TechieVideoEditor
Comment=Native GPU-accelerated desktop video editor
Exec=TechieVideoEditor %F
Icon=techievideoeditor
Categories=AudioVideo;Video;AudioVideoEditing;
Terminal=false
EOF

step "Bundling Qt & creating TechieVideoEditor.AppImage"
export QMAKE="$qmake_bin"
export QML_SOURCES_PATHS="$root/app:$root/ui"
export EXTRA_QT_PLUGINS="xcbglintegrations;wayland-graphics-integration-client;tls"
export OUTPUT="$out/TechieVideoEditor.AppImage"
# Support running inside containers / CI runners without FUSE
export APPIMAGE_EXTRACT_AND_RUN=1
export PATH="$tools_dir:$PATH"

deploy_args=(
  --appdir "$appdir"
  --executable "$appdir/usr/bin/TechieVideoEditor"
  --desktop-file "$desktop_file"
  --icon-file "$icon_file"
  --plugin qt
  --output appimage
)
[ -x "$appdir/usr/bin/tve-pluginscan" ] && deploy_args+=(--executable "$appdir/usr/bin/tve-pluginscan")

"$linuxdeploy" "${deploy_args[@]}"
chmod +x "$OUTPUT"
printf '\nDone: %s\n' "$OUTPUT"
