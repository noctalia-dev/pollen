{
  lib,
  pam,
  stdenv,
  tomlplusplus,
  pollen-toolkit,
}:
stdenv.mkDerivation {
  pname = "pollen-greeter";
  inherit (pollen-toolkit) version nativeBuildInputs;
  src = lib.fileset.toSource {
    root = ../..;
    fileset = lib.fileset.unions [
      ../../VERSION
      ../../meson.build
      ../../meson.options
      ../../toolkit
      ../../protocols/ipc
      ../../protocols/wayland/umbriel-shell-material-v1.xml
      ../../protocols/pollen-desktop-ipc
      ../../brand/colors/pollen.json
      ../../greeter/meson.build
      ../../greeter/service
      ../../greeter/src
      ../../greeter/assets
    ];
  };
  buildInputs = [
    pollen-toolkit
    pam
    tomlplusplus
  ]
  ++ pollen-toolkit.uiDependencies;
  mesonFlags = [
    "-Dauto_features=disabled"
    "-Dgreeter=enabled"
    "-Dtoolkit_libdir=${pollen-toolkit}/lib/pollen"
    "-Dtests=disabled"
  ];
  mesonInstallTags = [ "pollen-greeter" ];
  meta = {
    description = "Login and lock screen for Pollen";
    mainProgram = "pollen-greeter";
    license = lib.licenses.mit;
    platforms = lib.platforms.linux;
  };
}
