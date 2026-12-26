{
  umbriel,
  portal ? null,
  luciole ? null,
}:
assert luciole != null -> portal != null;
let
  # Test local checkouts together without adding flake inputs.
  checkout = path: builtins.getFlake "git+file://${toString path}";
  system = builtins.currentSystem;
  pollen = checkout ../.;
  pkgs = pollen.inputs.nixpkgs.legacyPackages.${system};
  compositor = (checkout umbriel).packages.${system}.default;
  inherit (pollen.packages.${system}) pollen-desktop pollen-greeter pollen-session;
  portals = import ./portals.nix {
    inherit pkgs pollen-session;
    backend = (checkout portal).packages.${system}.default;
    chooser = if luciole == null then null else (checkout luciole).packages.${system}.default;
  };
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
    imports = pkgs.lib.optional (portal != null) portals.module;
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
      pkgs.polkit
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
    security.polkit = {
      enable = true;
      # Offer another identity first so the password check proves that the
      # agent chose the eligible signed-in user.
      adminIdentities = [
        "unix-user:root"
        "unix-user:tester"
      ];
    };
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

    with subtest("Cancel an authorization request in the signed-in session"):
        machine.wait_for_unit("pollen-polkit.service", user="tester")
        agent = machine.get_unit_property("pollen-polkit.service", "MainPID", user="tester")
        # A second agent for the same login must exit quietly without displacing the first.
        duplicate = user + "systemd-run --user --pipe --quiet --wait ${pollen-desktop}/bin/pollen-polkit"
        machine.succeed(f"{duplicate} >/tmp/duplicate 2>&1 && test ! -s /tmp/duplicate")
        # Check authorization for a process that survives a Desktop restart. Never run a privileged command.
        check = f"pkcheck --action-id org.freedesktop.policykit.exec --allow-user-interaction --process {supervisor}"
        def request(marker, *, visible=True):
            machine.succeed(f"(status=0; {check} || status=$?; echo $status > {marker}) </dev/null >{marker}.log 2>&1 &")
            if visible:
                machine.wait_for_text("Authentication required", timeout=30)
        machine.send_key("backspace")
        request("/tmp/cancelled")
        machine.send_key("esc")
        machine.wait_until_succeeds("grep -Fx 3 /tmp/cancelled", timeout=30)

    with subtest("Approve an outstanding request after Desktop restarts"):
        request("/tmp/approved")
        machine.screenshot("polkit")
        machine.succeed(f"kill -KILL {desktop}")
        machine.wait_until_succeeds(f"test ! -d /proc/{desktop}")
        machine.wait_until_succeeds(user + "pollen-msg config-get shell.offline_mode")
        desktop = int(machine.succeed(f"pgrep -u tester -P {supervisor}"))
        machine.wait_for_text("Authentication required", timeout=30)
        machine.send_chars("wrong\n")
        machine.wait_for_text("Authentication failed", timeout=30)
        machine.screenshot("polkit-rejected")
        machine.send_chars("testonly\n")
        machine.wait_until_succeeds("grep -Fx 0 /tmp/approved", timeout=30)
        assert agent == machine.get_unit_property("pollen-polkit.service", "MainPID", user="tester")

    with subtest("Cancel pending authentication on lock and decline requests while locked"):
        request("/tmp/before-lock")
        request("/tmp/queued", visible=False)
        machine.send_chars("abc")
        machine.succeed(user + "pollen-msg session-lock")
        machine.wait_until_succeeds(locked + " | grep -Fx yes")
        machine.wait_until_succeeds("grep -Fx 3 /tmp/before-lock", timeout=30)
        machine.wait_until_succeeds("grep -Fx 3 /tmp/queued", timeout=30)
        request("/tmp/during-lock", visible=False)
        machine.wait_until_succeeds("grep -Fx 3 /tmp/during-lock", timeout=30)
        assert agent == machine.get_unit_property("pollen-polkit.service", "MainPID", user="tester")

    with subtest("Keep the session locked across a Greeter crash"):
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

    ${pkgs.lib.optionalString (portal != null) portals.testScript}

    with subtest("Return to the login screen with a fresh request pending"):
        request("/tmp/logout")
        machine.succeed(user + "umbriel msg session-quit skip-confirmation")
        machine.wait_until_succeeds("grep -Ex '[13]' /tmp/logout", timeout=30)
        machine.wait_until_succeeds("pgrep -u greeter -x pollen-greeter")
        machine.wait_for_text("Pollen")
        machine.fail(f"test -d /proc/{desktop}")
        machine.fail(f"test -d /proc/{agent}")
        machine.screenshot("logout")
  '';
}
