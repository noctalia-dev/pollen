{ pkgs, packages }:
let
  inherit (packages)
    luciole
    pinentry-pollen
    pollen-calc
    pollen-toolkit
    pollen-settings
    pollen-desktop
    pollen-greeter
    pollen-session
    umbriel
    xdg-desktop-portal-umbriel
    ;
  shell =
    component: inputsFrom:
    let
      withLuciole = pkgs.lib.elem luciole inputsFrom;
      withUmbriel = pkgs.lib.elem umbriel inputsFrom;
      withPortal = pkgs.lib.elem xdg-desktop-portal-umbriel inputsFrom;
    in
    pkgs.mkShell {
      inherit inputsFrom;
      POLLEN_COMPONENT = component;
      # `just run` starts the build-tree binary without the installed GIO wrapper.
      shellHook =
        pkgs.lib.optionalString (pkgs.lib.elem pollen-desktop inputsFrom) ''
          export XDG_DATA_DIRS="$GSETTINGS_SCHEMAS_PATH:''${XDG_DATA_DIRS:-/usr/local/share:/usr/share}"
          export GIO_EXTRA_MODULES="${pkgs.dconf.lib}/${pkgs.glib.gioModuleDir}''${GIO_EXTRA_MODULES:+:$GIO_EXTRA_MODULES}"
        ''
        + pkgs.lib.optionalString withLuciole ''
          export XDG_DATA_DIRS="''${XDG_DATA_DIRS:-/usr/local/share:/usr/share}:${luciole.dataDirs}"
          export GIO_EXTRA_MODULES="''${GIO_EXTRA_MODULES:+$GIO_EXTRA_MODULES:}${luciole.gioModules}"
          # The build-tree toolkit loads libheif at runtime for AVIF thumbnails.
          export LD_LIBRARY_PATH="${
            pkgs.lib.makeLibraryPath [ pkgs.libheif ]
          }''${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
        '';
      # Meson's debug and sanitizer builds use -O0, which glibc fortify rejects.
      hardeningDisable = [
        "fortify"
        "fortify3"
      ];
      packages =
        with pkgs;
        [
          just
          python3
          llvmPackages_23.clang-tools
          nixfmt
          gdb
        ]
        ++ lib.optional (lib.elem pollen-settings inputsFrom) nodejs
        ++ lib.optional (withLuciole || withUmbriel || withPortal) dbus
        ++ lib.optionals withLuciole ([ glib.bin ] ++ luciole.helpers)
        ++ lib.optionals withUmbriel [
          bashInteractive
          dinit
          foot
          grim
          imagemagick
          jq
          wl-clipboard
          xwayland
        ]
        ++ lib.optionals withPortal [
          libei
          pipewire
        ];
    };
in
{
  default = shell "" [
    luciole
    pinentry-pollen
    pollen-calc
    pollen-toolkit
    pollen-settings
    pollen-desktop
    pollen-greeter
    pollen-session
    umbriel
    xdg-desktop-portal-umbriel
  ];
  umbriel = shell "umbriel" [
    pollen-toolkit
    umbriel
  ];
  xdg-desktop-portal-umbriel = shell "portal" [
    pollen-toolkit
    xdg-desktop-portal-umbriel
  ];
  pollen-calc = shell "calculator" [
    pollen-toolkit
    pollen-calc
  ];
  luciole = shell "luciole" [
    pollen-toolkit
    luciole
  ];
  pinentry-pollen = shell "pinentry" [
    pollen-toolkit
    pinentry-pollen
  ];
  pollen-toolkit = shell "toolkit" [ pollen-toolkit ];
  pollen-greeter = shell "greeter" [
    pollen-toolkit
    pollen-greeter
  ];
  pollen-session = shell "session" [ pollen-session ];
  pollen-settings = shell "settings" [
    pollen-toolkit
    pollen-settings
  ];
  pollen-desktop = shell "desktop" [
    pollen-toolkit
    pollen-desktop
  ];
}
