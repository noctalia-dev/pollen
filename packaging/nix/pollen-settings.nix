{
  lib,
  libxcrypt,
  libxcursor,
  pipewire,
  stdenv,
  pollen-toolkit,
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
      ../../protocols/ipc
      ../../protocols/wayland/umbriel-shell-material-v1.xml
      ../../protocols/umbriel-ipc
      ../../protocols/pollen-desktop-ipc
      ../../brand
      ../../settings/meson.build
      ../../settings/src
      ../../settings/assets
      ../../settings/data
    ];
  };
  buildInputs = [
    pollen-toolkit
    libxcrypt
    libxcursor
    pipewire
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
