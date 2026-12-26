{
  lib,
  stdenv,
  meson,
  ninja,
  pkg-config,
  wayland-scanner,
  wayland,
  wayland-protocols,
  libglvnd,
  libxkbcommon,
  freetype,
  fontconfig,
  cairo,
  glib,
  pango,
  harfbuzz,
  librsvg,
  libwebp,
  libjxl,
  lcms2,
  libheif,
  nlohmann_json,
  stb,
  autoAddDriverRunpath,
}:

let
  # The private codec dependencies are only needed to compile the library.
  uiDependencies = [
    wayland
    wayland-protocols
    libglvnd
    libxkbcommon
    freetype
    fontconfig
    cairo
    glib
    pango
    harfbuzz
    nlohmann_json
  ];
in
stdenv.mkDerivation {
  pname = "pollen-toolkit";
  version = lib.fileContents ../../VERSION;
  src = lib.fileset.toSource {
    root = ../..;
    fileset = lib.fileset.unions [
      ../../VERSION
      ../../meson.build
      ../../meson.options
      ../../protocols/ipc
      ../../protocols/pollen-desktop-ipc
      ../../protocols/wayland/umbriel-shell-material-v1.xml
      ../../third_party
      ../../toolkit
    ];
  };
  nativeBuildInputs = [
    meson
    ninja
    pkg-config
    wayland-scanner
    autoAddDriverRunpath
  ];
  buildInputs = uiDependencies ++ [
    librsvg
    libwebp
    libjxl
    lcms2
    stb
  ];
  passthru = { inherit uiDependencies; };
  mesonFlags = [
    "-Dauto_features=disabled"
    "-Dtoolkit=true"
    "-Dtests=disabled"
  ];
  mesonInstallTags = [ "pollen-toolkit" ];
  # libheif is opened at runtime, so the linker leaves no reference to it.
  postFixup = ''
    patchelf --add-rpath "${lib.makeLibraryPath [ libheif ]}" "$out/lib/pollen/libpollen-toolkit.so"
  '';
  meta = {
    description = "Private UI toolkit for Pollen";
    license = lib.licenses.mit;
    platforms = lib.platforms.linux;
  };
}
