#!/usr/bin/env bash
set -euo pipefail

if [[ $# != 2 ]]; then
    printf 'Usage: APPIMAGETOOL=/path/to/appimagetool APPIMAGE_RUNTIME=/path/to/runtime %s <cmake-build-dir> <output.AppImage>\n' "$0" >&2
    exit 2
fi
: "${APPIMAGETOOL:?Point to the official appimagetool executable}"
: "${APPIMAGE_RUNTIME:?Point to the matching official AppImage Type 2 runtime}"

script_dir=$(cd -- "$(dirname -- "$0")" && pwd)
plugins_dir=$(qtpaths6 --query QT_INSTALL_PLUGINS)
translations_dir=$(qtpaths6 --query QT_INSTALL_TRANSLATIONS)
if [[ ! -f "$plugins_dir/iconengines/libqsvgicon.so" ]]; then
    printf 'The Qt SVG icon engine is required to package PASIU. On Fedora, install qt6-qtsvg.\n' >&2
    exit 1
fi
app_work=$(mktemp -d "${TMPDIR:-/tmp}/pasiu-appimage.XXXXXXXX")
trap 'rm -rf -- "$app_work"' EXIT
appdir="$app_work/PASIU.AppDir"
libdir="$appdir/usr/lib"
qt_plugins="$libdir/qt6/plugins"

cmake --install "$1" --prefix "$appdir/usr"
install -m 0755 -- "$script_dir/AppRun" "$appdir/AppRun"
ln -s usr/share/applications/pasiu.desktop "$appdir/pasiu.desktop"
ln -s usr/share/icons/hicolor/256x256/apps/pasiu.png "$appdir/pasiu.png"
ln -s pasiu.png "$appdir/.DirIcon"
install -d -- "$appdir/usr/share/qt6/translations"
if [[ -f "$translations_dir/qtbase_pl.qm" ]]; then
    install -m 0644 -- "$translations_dir/qtbase_pl.qm" "$appdir/usr/share/qt6/translations/"
fi

cat > "$appdir/usr/bin/qt.conf" <<'EOF'
[Paths]
Prefix=..
Libraries=lib
Plugins=lib/qt6/plugins
Translations=share/qt6/translations
EOF

plugins=(
    platforms/libqoffscreen.so platforms/libqxcb.so platforms/libqwayland.so
    platformthemes/libqxdgdesktopportal.so
    platforms/libqwayland-generic.so platforms/libqwayland-egl.so
    wayland-shell-integration/libxdg-shell.so
    wayland-decoration-client/libbradient.so
    wayland-graphics-integration-client/libqt-plugin-wayland-egl.so
    xcbglintegrations/libqxcb-egl-integration.so xcbglintegrations/libqxcb-glx-integration.so
    iconengines/libqsvgicon.so
    imageformats/libqjpeg.so imageformats/libqtiff.so imageformats/libqwebp.so
    tls/libqcertonlybackend.so tls/libqopensslbackend.so
)
binaries=("$appdir/usr/bin/pasiu")
for plugin in "${plugins[@]}"; do
    if [[ -f "$plugins_dir/$plugin" ]]; then
        install -D -m 0755 -- "$plugins_dir/$plugin" "$qt_plugins/$plugin"
        binaries+=("$qt_plugins/$plugin")
    fi
done

ldd "${binaries[@]}" > "$app_work/dependencies"
if grep -Fq 'not found' "$app_work/dependencies"; then
    grep -F 'not found' "$app_work/dependencies" >&2
    exit 1
fi

awk '$2 == "=>" && $3 ~ /^\// { print $1, $3 }' "$app_work/dependencies" | sort -u > "$app_work/libraries"
while read -r name path; do
    case "$name" in
        # use the host libraries for the c runtime and graphics stack
        ld-linux*|libc.so.*|libm.so.*|libmvec.so.*|libpthread.so.*|libdl.so.*|librt.so.*|libresolv.so.*|\
        libGL.so.*|libGLX.so.*|libGLdispatch.so.*|libEGL.so.*|libOpenGL.so.*|libdrm.so.*|libgbm.so.*|libwayland-*|\
        libX11*|libXau.so.*|libXdmcp.so.*|libXext.so.*|libxcb*|libxkbcommon*)
            continue ;;
    esac
    install -m 0755 -- "$path" "$libdir/$name"
done < "$app_work/libraries"

for package in qt6-qtbase qt6-qtbase-gui qt6-qtimageformats qt6-qtsvg qt6-qttranslations qt6-qtwayland; do
    if [[ -d "/usr/share/licenses/$package" ]]; then
        install -d -- "$appdir/usr/share/licenses/"
        cp -R -- "/usr/share/licenses/$package" "$appdir/usr/share/licenses/"
    fi
done

ARCH=$(uname -m) APPIMAGE_EXTRACT_AND_RUN=1 "$APPIMAGETOOL" --no-appstream \
    --runtime-file "$APPIMAGE_RUNTIME" --mksquashfs-opt -processors --mksquashfs-opt 4 \
    "$appdir" "$2"
chmod a+x -- "$2"
