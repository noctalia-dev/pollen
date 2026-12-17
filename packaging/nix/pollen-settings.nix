{
  lib,
  stdenv,
  pollen-toolkit,
  tomlplusplus,
}:
stdenv.mkDerivation {
  pname = "pollen-settings";
  inherit (pollen-toolkit) version nativeBuildInputs;
  src = lib.fileset.toSource {
    root = ../..;
    fileset = lib.fileset.unions [
      ../../VERSION
      ../../meson.build
      ../../meson.options
      ../../toolkit
      ../../brand
      ../../protocols
      ../../settings/meson.build
      ../../settings/src
      ../../settings/assets
      ../../settings/data
    ];
  };
  buildInputs = [
    pollen-toolkit
    tomlplusplus
  ]
  ++ pollen-toolkit.uiDependencies;
  mesonFlags = [
    "-Dauto_features=disabled"
    "-Dsettings=enabled"
    "-Dtoolkit_libdir=${pollen-toolkit}/lib/pollen"
    "-Dtests=disabled"
  ];
  mesonInstallTags = [ "pollen-settings" ];
  meta = {
    description = "Pollen Settings";
    mainProgram = "pollen-settings";
    license = lib.licenses.mit;
    platforms = lib.platforms.linux;
  };
}
