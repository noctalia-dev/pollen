{
  lib,
  stdenv,
  meson,
  ninja,
  pkg-config,
  pollen-desktop,
}:
stdenv.mkDerivation {
  pname = "pollen-session";
  version = lib.fileContents ../../VERSION;
  src = lib.fileset.toSource {
    root = ../..;
    fileset = lib.fileset.unions [
      ../../VERSION
      ../../meson.build
      ../../meson.options
      ../../session
    ];
  };
  nativeBuildInputs = [
    meson
    ninja
    pkg-config
  ];
  mesonFlags = [
    "-Dauto_features=disabled"
    "-Dsession=enabled"
    "-Dtests=disabled"
  ];
  mesonInstallTags = [ "pollen-session" ];
  postInstall = ''
    substituteInPlace "$out/bin/pollen-session" \
      "$out/lib/systemd/user/pollen-desktop.service" \
      "$out/lib/dinit.d/user/pollen-desktop" \
      --replace-fail "$out/bin/pollen-desktop" "${pollen-desktop}/bin/pollen-desktop"
  '';
  passthru.providedSessions = [ "pollen" ];
  meta = {
    description = "Pollen Wayland session";
    mainProgram = "pollen-session";
    license = lib.licenses.mit;
    platforms = lib.platforms.linux;
  };
}
