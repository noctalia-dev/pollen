{
  lib,
  stdenv,
  libassuan,
  libgpg-error,
  pollen-toolkit,
  terminalPinentry ? null,
}:
stdenv.mkDerivation {
  pname = "pinentry-pollen";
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
      ../../brand/colors/pollen.json
      ../../pinentry
    ];
  };
  buildInputs = [
    pollen-toolkit
    libassuan
    libgpg-error
  ]
  ++ pollen-toolkit.uiDependencies;
  mesonFlags = [
    "-Dauto_features=disabled"
    "-Dpinentry=enabled"
    "-Dtoolkit_libdir=${pollen-toolkit}/lib/pollen"
    "-Dtests=disabled"
  ]
  ++ lib.optional (terminalPinentry != null) "-Dpinentry_terminal=${lib.getExe terminalPinentry}";
  mesonInstallTags = [ "pinentry-pollen" ];
  meta = {
    description = "Pollen's Wayland passphrase prompt for GnuPG";
    mainProgram = "pinentry-pollen";
    license = lib.licenses.mit;
    platforms = lib.platforms.linux;
  };
}
