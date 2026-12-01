#!/usr/bin/env bash
# Builds build/deb/TechieVideoEditor.deb on Debian / Ubuntu Linux.
#
# Usage:
#   VCPKG_ROOT="$HOME/vcpkg" ./tools/make_deb.sh
#   SKIP_BUILD=1 ./tools/make_deb.sh   # reuse existing build/linux-release
set -euo pipefail

cd "$(dirname "$0")/.."
root="$PWD"

step() { printf '\n== %s\n' "$*"; }
fail() { printf 'make_deb: %s\n' "$*" >&2; exit 1; }

command -v dpkg-deb >/dev/null || fail "dpkg-deb is required (sudo apt install dpkg-dev)"
[ -n "${VCPKG_ROOT:-}" ] || [ "${SKIP_BUILD:-0}" = "1" ] || fail "set VCPKG_ROOT (e.g. export VCPKG_ROOT=\$HOME/vcpkg)"

version="$(sed -nE 's/^[[:space:]]*VERSION[[:space:]]+([0-9]+\.[0-9]+\.[0-9]+).*/\1/p' "$root/CMakeLists.txt" | head -n1)"
version="${version:-0.0.1}"
arch="$(dpkg --print-architecture)"
build="$root/build/linux-release"
out="$root/build/deb"
pkg="$out/techievideoeditor_${version}_${arch}"

if [ "${SKIP_BUILD:-0}" != "1" ]; then
  step "Configuring & building (linux-release)"
  if [ ! -f "$build/build.ninja" ]; then
    cmake_args=(--preset linux-release)
    [ -n "${QT_PREFIX:-}" ] && cmake_args+=(-DCMAKE_PREFIX_PATH="$QT_PREFIX")
    cmake "${cmake_args[@]}"
  fi
  cmake --build --preset linux-release
fi

bin="$build/app/TechieVideoEditor"
scan="$build/app/tve-pluginscan"
[ -x "$bin" ] || fail "built binary not found: $bin"

step "Staging Debian package ($arch, v$version)"
rm -rf "$out"
mkdir -p \
  "$pkg/DEBIAN" \
  "$pkg/opt/techievideoeditor" \
  "$pkg/usr/bin" \
  "$pkg/usr/share/applications" \
  "$pkg/usr/share/icons/hicolor/256x256/apps" \
  "$pkg/usr/share/doc/techievideoeditor"

install -m 755 "$bin" "$pkg/opt/techievideoeditor/TechieVideoEditor"
[ -x "$scan" ] && install -m 755 "$scan" "$pkg/opt/techievideoeditor/tve-pluginscan"
[ -f "$build/app/libonnxruntime.so.1" ] && install -m 755 "$build/app/libonnxruntime.so.1" "$pkg/opt/techievideoeditor/libonnxruntime.so.1"
ln -s /opt/techievideoeditor/TechieVideoEditor "$pkg/usr/bin/techievideoeditor"

if [ -f "$root/app/AppIcon.png" ]; then
  install -m 644 "$root/app/AppIcon.png" "$pkg/usr/share/icons/hicolor/256x256/apps/techievideoeditor.png"
fi
cp "$root/licenses/"*.txt "$pkg/usr/share/doc/techievideoeditor/" 2>/dev/null || true

cat > "$pkg/usr/share/applications/techievideoeditor.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=TechieVideoEditor
Comment=Native GPU-accelerated desktop video editor
Exec=/usr/bin/techievideoeditor %F
Icon=techievideoeditor
Categories=AudioVideo;Video;AudioVideoEditing;
Terminal=false
EOF

cat > "$pkg/DEBIAN/control" <<EOF
Package: techievideoeditor
Version: ${version}
Section: video
Priority: optional
Architecture: ${arch}
Maintainer: TechieVideoEditor Team <dev@techievideoeditor.com>
Depends: libqt6core6t64 | libqt6core6, libqt6gui6t64 | libqt6gui6, libqt6quick6, libqt6quickcontrols2-6, libqt6network6t64 | libqt6network6, libqt6shadertools6, qml6-module-qtquick, qml6-module-qtquick-controls, qml6-module-qtquick-layouts, qml6-module-qtquick-window, qml6-module-qtquick-templates, libgl1, libasound2t64 | libasound2
Description: Native GPU-accelerated desktop video editor
 TechieVideoEditor is a C++20 and Qt 6 Quick non-linear video editor.
EOF

step "Building TechieVideoEditor.deb"
dpkg-deb --build --root-owner-group "$pkg" "$out/TechieVideoEditor.deb"
printf '\nDone: %s\n' "$out/TechieVideoEditor.deb"
