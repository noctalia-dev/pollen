{
  lib,
  stdenv,
  pollen-toolkit,
  makeBinaryWrapper,
  wayland,
  wayland-protocols,
  wlroots_0_20,
  libxkbcommon,
  libinput,
  libei,
  systemd,
  pixman,
  cairo,
  libpng,
  pango,
  libGL,
  libdrm,
  libdisplay-info,
  libgbm,
  libxcb,
  libxcb-wm,
  lcms2,
  jemalloc,
  tomlplusplus,
  nlohmann_json,
  xwayland,
  rev ? "local",
}:
stdenv.mkDerivation {
  pname = "umbriel";
  inherit (pollen-toolkit) version;
  src = lib.fileset.toSource {
    root = ../..;
    fileset = lib.fileset.unions [
      ../../VERSION
      ../../meson.build
      ../../meson.options
      ../../brand/logo
      ../../toolkit
      ../../protocols/ipc
      ../../protocols/wayland
      ../../protocols/pollen-desktop-ipc
      ../../protocols/shell-completion
      ../../umbriel
    ];
  };
  nativeBuildInputs = pollen-toolkit.nativeBuildInputs ++ [ makeBinaryWrapper ];
  buildInputs = [
    pollen-toolkit
    wayland
    wayland-protocols
    wlroots_0_20
    libxkbcommon
    libinput
    libei
    systemd
    pixman
    cairo
    libpng
    pango
    libGL
    libdrm
    libdisplay-info
    libgbm
    libxcb
    libxcb-wm
    lcms2
    tomlplusplus
    nlohmann_json
  ]
  ++ pollen-toolkit.uiDependencies
  ++ lib.optional stdenv.hostPlatform.isGnu jemalloc;
  mesonBuildType = "release";
  mesonFlags = [
    "-Dauto_features=disabled"
    "-Dumbriel=enabled"
    "-Dtests=disabled"
    "-Dtoolkit_libdir=${pollen-toolkit}/lib/pollen"
    "-Dumbriel_harness=disabled"
    "-Dumbriel_lcms2=enabled"
    (lib.mesonEnable "jemalloc" stdenv.hostPlatform.isGnu)
  ];
  mesonInstallTags = [ "umbriel" ];
  postPatch = ''
    substituteInPlace umbriel/meson.build \
      --replace-fail "fallback: 'unknown'" "fallback: '${rev}'" \
      --replace-fail "'VCS_TAG', 'unknown'" "'VCS_TAG', '${rev}'"
  '';
  postInstall = ''
    substituteInPlace "$out/share/wayland-sessions/umbriel.desktop" \
      --replace-fail 'Icon=umbriel' "Icon=$out/share/icons/hicolor/scalable/apps/umbriel.svg" \
      --replace-fail 'Exec=start-umbriel' "Exec=$out/bin/start-umbriel"
    wrapProgram "$out/bin/umbriel" --prefix PATH : "${lib.makeBinPath [ xwayland ]}"
  '';
  passthru.providedSessions = [ "umbriel" ];
  meta = {
    description = "Wayland compositor built on wlroots";
    mainProgram = "umbriel";
    license = lib.licenses.mit;
    platforms = lib.platforms.linux;
  };
}
