{
  lib,
  stdenv,
  pollen-toolkit,
  sdbus-cpp_2,
  systemd,
  pipewire,
  libdrm,
  libgbm,
  tomlplusplus,
}:
stdenv.mkDerivation {
  pname = "xdg-desktop-portal-umbriel";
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
      ../../protocols/umbriel-ipc
      ../../protocols/pollen-desktop-ipc
      ../../portal
    ];
  };
  buildInputs = [
    pollen-toolkit
    sdbus-cpp_2
    systemd
    pipewire
    libdrm
    libgbm
    tomlplusplus
  ]
  ++ pollen-toolkit.uiDependencies;
  mesonBuildType = "release";
  mesonFlags = [
    "-Dauto_features=disabled"
    "-Dportal=enabled"
    "-Dtests=disabled"
    "-Dtoolkit_libdir=${pollen-toolkit}/lib/pollen"
  ];
  mesonInstallTags = [ "xdg-desktop-portal-umbriel" ];
  meta = {
    description = "xdg-desktop-portal backend for the Umbriel compositor";
    license = lib.licenses.mit;
    platforms = lib.platforms.linux;
  };
}
