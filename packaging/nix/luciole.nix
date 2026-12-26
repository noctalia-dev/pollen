{
  lib,
  stdenv,
  fetchurl,
  fetchFromGitHub,
  glib,
  glib-networking,
  gsettings-desktop-schemas,
  dconf,
  gvfs,
  curl,
  libxml2,
  libpng,
  libarchive,
  xz,
  acl,
  librsvg,
  gdk-pixbuf,
  libglycin,
  glycin-loaders,
  stb,
  ffmpeg,
  ffmpegthumbnailer,
  bat,
  bubblewrap,
  poppler-utils,
  _7zz,
  tomlplusplus,
  makeWrapper,
  adwaita-icon-theme,
  shared-mime-info,
  xdg-terminal-exec,
  pollen-toolkit,
}:
let
  stb' = stb.overrideAttrs (_: {
    version = "unstable-2025-10-26";
    src = fetchFromGitHub {
      owner = "nothings";
      repo = "stb";
      rev = "f1c79c02822848a9bed4315b12c8c8f3761e1296";
      hash = "sha256-BlyXJtAI7WqXCTT3ylww8zoG0hBxaojJnQDvdQOXJPE=";
    };
  });
  pixbufWithGlycin = gdk-pixbuf.overrideAttrs (previous: {
    # 2.44.8 requires Glycin 2.2; the pinned collection provides its 2.1 API.
    version = "2.44.6";
    src = fetchurl {
      url = "https://download.gnome.org/sources/gdk-pixbuf/2.44/gdk-pixbuf-2.44.6.tar.xz";
      hash = "sha256-FAwtC4mfz4U+6SsmNzydwijbzeCCCkJGaT9DKKJ0Zvo=";
    };
    buildInputs = (previous.buildInputs or [ ]) ++ [
      libglycin
      glycin-loaders
      shared-mime-info
    ];
    preBuild = (previous.preBuild or "") + ''
      export XDG_DATA_DIRS="${glycin-loaders}/share:${shared-mime-info}/share:''${XDG_DATA_DIRS:-}"
    '';
    mesonFlags =
      builtins.filter (
        flag:
        !(lib.any (name: lib.hasPrefix "-D${name}=" flag) [
          "glycin"
          "builtin_loaders"
          "png"
          "jpeg"
          "gif"
          "tiff"
          "others"
          "legacy_xpm"
        ])
      ) previous.mesonFlags
      ++ [
        "-Dglycin=enabled"
        "-Dbuiltin_loaders=glycin"
        "-Dpng=disabled"
        "-Djpeg=disabled"
        "-Dgif=disabled"
        "-Dtiff=disabled"
        "-Dothers=disabled"
        "-Dlegacy_xpm=disabled"
      ];
  });
  svgWithGlycin = librsvg.override { gdk-pixbuf = pixbufWithGlycin; };
  helpers = [
    xdg-terminal-exec
    ffmpeg
    ffmpegthumbnailer
    bat
    bubblewrap
    poppler-utils
    _7zz
  ];
  gioModules = lib.makeSearchPath glib.gioModuleDir [
    gvfs
    glib-networking
    dconf.lib
  ];
  dataDirs = "${glib.getSchemaDataDirPath gsettings-desktop-schemas}:${
    lib.makeSearchPath "share" [
      adwaita-icon-theme
      shared-mime-info
      glycin-loaders
    ]
  }";
in
stdenv.mkDerivation {
  pname = "luciole";
  inherit (pollen-toolkit) version;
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
      ../../luciole
    ];
  };
  nativeBuildInputs = pollen-toolkit.nativeBuildInputs ++ [ makeWrapper ];
  buildInputs = [
    pollen-toolkit
    curl
    libxml2
    libpng
    libarchive
    xz
    acl
    pixbufWithGlycin
    svgWithGlycin
    glycin-loaders
    stb'
    tomlplusplus
  ]
  ++ pollen-toolkit.uiDependencies;
  mesonFlags = [
    "-Dauto_features=disabled"
    "-Dluciole=enabled"
    "-Dtoolkit_libdir=${pollen-toolkit}/lib/pollen"
    "-Dtests=disabled"
  ];
  mesonInstallTags = [ "luciole" ];
  passthru = { inherit helpers gioModules dataDirs; };
  postFixup = ''
    wrapProgram "$out/bin/luciole" \
      --suffix PATH : "${lib.makeBinPath helpers}" \
      --suffix GIO_EXTRA_MODULES : "${gioModules}" \
      --suffix XDG_DATA_DIRS : "${dataDirs}"
  '';
  meta = {
    description = "Luciole file manager and file chooser portal";
    mainProgram = "luciole";
    license = lib.licenses.mit;
    platforms = lib.platforms.linux;
  };
}
