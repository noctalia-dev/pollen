{
  lib,
  stdenv,
  pollen-toolkit,
  wrapGAppsNoGuiHook,
  gsettings-desktop-schemas,
  tomlplusplus,
  nlohmann_json,
  sdbus-cpp_2,
  polkit,
  curl,
  libical,
  libsecret,
  libsodium,
  pipewire,
  wireplumber,
  libsndfile,
  libqalculate,
  libxml2,
  md4c,
  libwebp,
  jemalloc,
}:
stdenv.mkDerivation {
  pname = "pollen-desktop";
  inherit (pollen-toolkit) version;
  nativeBuildInputs = pollen-toolkit.nativeBuildInputs ++ [ wrapGAppsNoGuiHook ];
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
      ../../protocols/shell-completion
      ../../third_party/meson.build
      ../../third_party/luau
      ../../brand
      ../../desktop
    ];
  };
  buildInputs = [
    pollen-toolkit
    gsettings-desktop-schemas
    tomlplusplus
    nlohmann_json
    sdbus-cpp_2
    polkit
    curl
    libical
    libsecret
    libsodium
    pipewire
    wireplumber
    libsndfile
    libqalculate
    libxml2
    md4c
    libwebp
  ]
  ++ lib.optional stdenv.hostPlatform.isGnu jemalloc
  ++ pollen-toolkit.uiDependencies;
  mesonFlags = [
    "-Dauto_features=disabled"
    "-Ddesktop=enabled"
    (lib.mesonEnable "jemalloc" stdenv.hostPlatform.isGnu)
    "-Dtoolkit_libdir=${pollen-toolkit}/lib/pollen"
    "-Dtests=disabled"
  ];
  mesonInstallTags = [ "pollen-desktop" ];
  dontWrapGApps = true;
  preFixup = ''
    wrapGApp "$out/bin/pollen-desktop"
  '';
  meta = {
    description = "Pollen Desktop";
    mainProgram = "pollen-desktop";
    license = lib.licenses.mit;
    platforms = lib.platforms.linux;
  };
}
