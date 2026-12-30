{
  lib,
  libqalculate,
  stdenv,
  tomlplusplus,
  pollen-toolkit,
}:
stdenv.mkDerivation {
  pname = "pollen-calc";
  inherit (pollen-toolkit) version nativeBuildInputs;
  src = lib.fileset.toSource {
    root = ../..;
    fileset = lib.fileset.unions [
      ../../VERSION
      ../../meson.build
      ../../meson.options
      ../../toolkit
      ../../protocols/ipc
      ../../protocols/wayland
      ../../protocols/pollen-desktop-ipc
      ../../calculator
    ];
  };
  buildInputs = [
    pollen-toolkit
    libqalculate
    tomlplusplus
  ]
  ++ pollen-toolkit.uiDependencies;
  mesonFlags = [
    "-Dauto_features=disabled"
    "-Dcalculator=enabled"
    "-Dtoolkit_libdir=${pollen-toolkit}/lib/pollen"
    "-Dtests=disabled"
  ];
  mesonInstallTags = [ "pollen-calc" ];
  meta = {
    description = "Pollen Calculator";
    mainProgram = "pollen-calc";
    license = lib.licenses.mit;
    platforms = lib.platforms.linux;
  };
}
