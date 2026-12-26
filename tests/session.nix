{ umbriel }:
let
  # Test the two local checkouts together, without pinning a second copy of Umbriel.
  checkout = path: builtins.getFlake "git+file://${toString path}";
  system = builtins.currentSystem;
  pollen = checkout ../.;
  pkgs = pollen.inputs.nixpkgs.legacyPackages.${system};
  compositor = (checkout umbriel).packages.${system}.default;
  inherit (pollen.packages.${system}) pollen-desktop pollen-greeter pollen-session;
  softwareRendering = {
    LIBGL_ALWAYS_SOFTWARE = "1";
    WLR_RENDERER_ALLOW_SOFTWARE = "1";
    WLR_BACKENDS = "drm,libinput";
  };
in
pkgs.testers.runNixOSTest {
  name = "pollen-session";
  requiredFeatures.kvm = false;
  enableOCR = true;

  nodes.machine = {
    virtualisation = {
      cores = 4;
      memorySize = 4096;
      qemu.options = pkgs.lib.optionals pkgs.stdenv.hostPlatform.isx86_64 [
        "-vga none -device virtio-gpu-pci"
      ];
    };
    hardware.graphics.enable = true;
    fonts.packages = [ pkgs.dejavu_fonts ];
    environment.sessionVariables = softwareRendering;
    systemd.services.greetd.environment = softwareRendering;
    environment.systemPackages = [
      compositor
      pollen-session
      pollen-desktop
      pollen-greeter
    ];
    environment.pathsToLink = [ "/share/wayland-sessions" ];
    systemd.packages = [
      compositor
      pollen-session
    ];
    services.displayManager.sessionPackages = [
      compositor
      pollen-session
    ];
    services.greetd = {
      enable = true;
      settings.default_session.command = "${compositor}/bin/umbriel --greeter ${pollen-greeter}/bin/pollen-greeter";
    };
    users.users.greeter = {
      home = "/var/lib/pollen-greeter";
      createHome = true;
      homeMode = "0700";
    };
    users.users.tester = {
      isNormalUser = true;
      uid = 1000;
      initialPassword = "testonly";
    };
  };

  testScript = ''
    machine.start()
    machine.wait_for_unit("greetd.service")
    user = "runuser -u tester -- env XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-0 "
    history = "/var/lib/pollen-greeter/.local/state/pollen-greeter/1000.session"

    with subtest("Choose Pollen and retry a rejected login"):
        machine.wait_for_text("Pollen")
        machine.screenshot("login")
        machine.send_key("ret")
        machine.wait_for_text("Password")
        machine.screenshot("password")
        machine.send_chars("wrong\n")
        machine.wait_for_text("Could not log in")
        machine.screenshot("login-rejected")
        machine.fail(f"test -e {history}")
        machine.send_key("ret")
        machine.wait_for_text("Password")
        machine.send_chars("testonly\n")
        machine.wait_until_succeeds(user + "pollen-msg config-get shell.offline_mode")
        machine.succeed(f"grep -Fx pollen {history}")
        machine.wait_for_unit("pollen-desktop.service", user="tester")
        machine.wait_for_unit("umbriel@pollen.service", user="tester")
        supervisor = machine.get_unit_property("pollen-desktop.service", "MainPID", user="tester")
        desktop = int(machine.succeed(f"pgrep -u tester -P {supervisor}"))
        session = machine.succeed("loginctl show-user tester -p Display --value").strip()
        locked = f"loginctl show-session {session} -p LockedHint --value"

    with subtest("Keep the session locked across a Greeter crash"):
        machine.succeed(user + "pollen-msg session-lock")
        machine.wait_until_succeeds(locked + " | grep -Fx yes")
        machine.wait_for_text("Password")
        locker = int(machine.succeed("pgrep -u tester -x pollen-greeter"))
        machine.succeed(f"kill -KILL {locker}")
        machine.wait_until_succeeds(f"pgrep -u tester -x pollen-greeter | grep -vx {locker}")
        machine.wait_for_text("Password")
        machine.succeed(locked + " | grep -Fx yes")
        machine.screenshot("lock")
        machine.send_chars("wrong\n")
        machine.wait_for_text("Could not unlock")
        machine.screenshot("unlock-rejected")
        machine.succeed(locked + " | grep -Fx yes")
        machine.send_key("ret")
        machine.wait_for_text("Password")
        machine.send_chars("testonly\n")
        machine.wait_until_succeeds(locked + " | grep -Fx no")
        machine.succeed(f"pgrep -u tester -P {supervisor} | grep -Fx {desktop}")
        machine.succeed(user + "pollen-msg config-get shell.offline_mode")

    with subtest("Return to the login screen"):
        machine.succeed(user + "umbriel msg session-quit skip-confirmation")
        machine.wait_until_succeeds("pgrep -u greeter -x pollen-greeter")
        machine.wait_for_text("Pollen")
        machine.fail(f"test -d /proc/{desktop}")
        machine.screenshot("logout")
  '';
}
