{
  lib,
  pam,
  stdenv,
  tomlplusplus,
  pollen-toolkit,
  umbriel ? null,
}:
stdenv.mkDerivation {
  pname = "pollen-greeter";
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
      ../../protocols/pollen-desktop-ipc
      ../../brand/colors/pollen.json
      ../../greeter/meson.build
      ../../greeter/service
      ../../greeter/src
      ../../greeter/assets
    ];
  };
  buildInputs = [
    pollen-toolkit
    pam
    tomlplusplus
  ]
  ++ pollen-toolkit.uiDependencies;
  mesonFlags = [
    "-Dauto_features=disabled"
    "-Dgreeter=enabled"
    "-Dtoolkit_libdir=${pollen-toolkit}/lib/pollen"
    "-Dtests=disabled"
  ]
  ++ lib.optionals (umbriel != null) [
    (lib.mesonOption "greeter_init" "systemd")
    (lib.mesonOption "greeter_dependencies" "dbus.service")
    (lib.mesonOption "greeter_umbriel" (lib.getExe umbriel))
    (lib.mesonOption "greeter_user" "pollen-greeter")
    (lib.mesonOption "greeter_state_dir" "/var/lib/pollen-greeter")
    (lib.mesonOption "greeter_service_dir" "${placeholder "out"}/lib/systemd/system")
  ];
  mesonInstallTags = [ "pollen-greeter" ];
  meta = {
    description = "Login and lock screen for Pollen";
    mainProgram = "pollen-greeter";
    license = lib.licenses.mit;
    platforms = lib.platforms.linux;
  };
}
