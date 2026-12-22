{ pkgs, packages }:
let
  inherit (packages) pollen-toolkit pollen-settings pollen-desktop;
  shell =
    component: inputsFrom:
    pkgs.mkShell {
      inherit inputsFrom;
      POLLEN_COMPONENT = component;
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
        ++ lib.optional (lib.elem pollen-settings inputsFrom) nodejs;
    };
in
{
  default = shell "" [
    pollen-toolkit
    pollen-settings
    pollen-desktop
  ];
  pollen-toolkit = shell "toolkit" [ pollen-toolkit ];
  pollen-settings = shell "settings" [
    pollen-toolkit
    pollen-settings
  ];
  pollen-desktop = shell "desktop" [
    pollen-toolkit
    pollen-desktop
  ];
}
