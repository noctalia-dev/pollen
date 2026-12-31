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
      ../../protocols/pollen-desktop-ipc
      ../../brand/logo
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
    substituteInPlace "$out/share/wayland-sessions/pollen.desktop" \
      --replace-fail 'Icon=pollen' "Icon=$out/share/icons/hicolor/scalable/apps/pollen.svg"
    # Restarting the compositor during a NixOS switch ends the user's session.
    substituteInPlace "$out/lib/systemd/user/umbriel@pollen.service" \
      --replace-fail '[Service]' $'[Service]\nX-RestartIfChanged=false'
    substituteInPlace "$out/bin/pollen-session" \
      "$out/lib/systemd/user/pollen-polkit.service" \
      "$out/lib/dinit.d/user/pollen-polkit" \
      --replace-fail "$out/bin/pollen-polkit" "${pollen-desktop}/bin/pollen-polkit"
    substituteInPlace "$out/bin/pollen-session" \
      --replace-fail "$out/libexec/pollen-desktop-recovery" "${pollen-desktop}/libexec/pollen-desktop-recovery" \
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
