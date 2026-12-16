{ lib, stdenv, meson, ninja, pkg-config, wayland-scanner, wayland, wayland-protocols,
  libglvnd, libxkbcommon, freetype, fontconfig, cairo, glib, pango, harfbuzz,
  librsvg, libwebp, libjxl, nlohmann_json, stb, fetchFromGitHub, autoAddDriverRunpath }:
let
  stb' = stb.overrideAttrs (_: {
    version = "unstable-2025-10-26";
    src = fetchFromGitHub {
      owner = "nothings";
      repo = "stb";
      rev = "f1c79c02822848a9bed4315b12c8c8f3761e1296";
      hash = "sha256-BlyXJtAI7WqXCTT3ylww8zoG0hBxaojJnQDvdQOXJPE=";
    };
  });
in stdenv.mkDerivation {
  pname = "pollen-settings";
  version = lib.fileContents ../VERSION;
  src = lib.cleanSourceWith {
    src = ../.;
    filter = path: type: lib.cleanSourceFilter path type &&
      !(type == "directory" && (builtins.elem (baseNameOf path) [ "build" "node_modules" ]
        || lib.hasPrefix "build-" (baseNameOf path))) && baseNameOf path != "result";
  };
  nativeBuildInputs = [ meson ninja pkg-config wayland-scanner autoAddDriverRunpath ];
  buildInputs = [
    wayland wayland-protocols libglvnd libxkbcommon freetype fontconfig cairo glib
    pango harfbuzz librsvg libwebp libjxl nlohmann_json stb'
  ];
  doCheck = true;
  meta = {
    description = "Unified Pollen desktop settings prototype";
    license = lib.licenses.mit;
    mainProgram = "pollen-settings";
    platforms = lib.platforms.linux;
  };
}
