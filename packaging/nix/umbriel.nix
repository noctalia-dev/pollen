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
      ../../protocols/ipc/lock.h
      ../../protocols/wayland
      ../../brand/logo
      ../../umbriel
    ];
  };
  nativeBuildInputs = pollen-toolkit.nativeBuildInputs ++ [ makeBinaryWrapper ];
  buildInputs = [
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
  ++ lib.optional stdenv.hostPlatform.isGnu jemalloc;
  mesonBuildType = "release";
  mesonFlags = [
    "-Dauto_features=disabled"
    "-Dumbriel=enabled"
    "-Dtests=disabled"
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
    $out/bin/umbriel completions bash | install -Dm644 /dev/stdin $out/share/bash-completion/completions/umbriel
    $out/bin/umbriel completions zsh | install -Dm644 /dev/stdin $out/share/zsh/site-functions/_umbriel
    $out/bin/umbriel completions fish | install -Dm644 /dev/stdin $out/share/fish/vendor_completions.d/umbriel.fish
    # Overview launches the matching toolkit's umbriel-app-icon by name.
    wrapProgram "$out/bin/umbriel" --prefix PATH : "${
      lib.makeBinPath [
        xwayland
        pollen-toolkit
      ]
    }"
  '';
  passthru.providedSessions = [ "umbriel" ];
  meta = {
    description = "Wayland compositor built on wlroots";
    mainProgram = "umbriel";
    license = lib.licenses.mit;
    platforms = lib.platforms.linux;
  };
}
