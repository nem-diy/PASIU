{ lib, stdenv, qt6, cmake, ninja, python3, makeWrapper, sane-backends, fontconfig }:
stdenv.mkDerivation {
  pname = "pasiu";
  version = (builtins.elemAt (builtins.match ".*project\\(pasiu VERSION ([0-9.]+) LANGUAGES.*" (builtins.readFile ../../CMakeLists.txt)) 0);
  src = lib.cleanSourceWith {
    src = ../..;
    filter = path: type: lib.cleanSourceFilter path type &&
      !(builtins.elem (baseNameOf path) [ ".build" "build" "dist" "result" "__pycache__" ]);
  };
  nativeBuildInputs = [ cmake ninja python3 qt6.wrapQtAppsHook makeWrapper ];
  buildInputs = [ qt6.qtbase qt6.qtsvg qt6.qtimageformats ];
  doCheck = true;
  preCheck = ''
    export QT_QPA_PLATFORM=offscreen
    export QT_PLUGIN_PATH="${qt6.qtsvg}/$qtPluginPrefix:${qt6.qtimageformats}/$qtPluginPrefix:${qt6.qtbase}/$qtPluginPrefix"
    export FONTCONFIG_FILE="${fontconfig.out}/etc/fonts/fonts.conf"
  '';
  qtWrapperArgs = [ "--prefix" "PATH" ":" (lib.makeBinPath [ sane-backends ]) ];
  meta = {
    description = "Native photo layout editor for accurate printing and scanning";
    mainProgram = "pasiu";
    platforms = [ "x86_64-linux" "aarch64-linux" ];
  };
}
