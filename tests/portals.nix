{
  pkgs,
  pollen-session,
  backend,
  chooser,
}:
let
  python = pkgs.python3.withPackages (ps: [ ps.pygobject3 ]);
  client = pkgs.writeShellScript "portal-client" ''
    export GST_PLUGIN_SYSTEM_PATH_1_0="${pkgs.pipewire}/lib/gstreamer-1.0:${pkgs.gst_all_1.gstreamer.out}/lib/gstreamer-1.0"
    export PATH="${pkgs.gst_all_1.gstreamer}/bin:$PATH"
    exec ${python}/bin/python3 -u ${./portal_client.py} "$@"
  '';
  picker = if chooser == null then "gtk" else "luciole";
in
{
  module = {
    programs.dconf.enable = true;
    services.pipewire.enable = true;
    xdg.portal = {
      enable = true;
      configPackages = [ pollen-session ];
      extraPortals = [
        backend
        pkgs.xdg-desktop-portal-gtk
      ]
      ++ pkgs.lib.optional (chooser != null) chooser;
    };
  };

  testScript = ''
    from datetime import timedelta

    def portal_request(operation, prompt, keys):
        # Use the session's activation environment, including its display and desktop name.
        output = f"/tmp/portal-{operation}"
        client = f"systemd-run --user --pipe --wait --quiet ${client} {operation}"
        machine.succeed(user + f"{client} </dev/null >{output} 2>&1 &")
        try:
            machine.wait_for_text(prompt, timeout=timedelta(seconds=40))
            machine.screenshot(f"portal-{operation}")
            if operation == "open":
                machine.succeed(user + "busctl --user status org.freedesktop.impl.portal.desktop.${picker}")
            for key in keys:
                machine.send_key(key)
            machine.wait_until_succeeds(f"grep -Fx success {output}", timeout=timedelta(seconds=30))
        finally:
            print(machine.succeed(f"cat {output}"))

    with subtest("Check Open and Save dialogs with the ${picker} portal"):
        portal_request("open", "Sample", ["down", "ret"])
        portal_request("save", "Sample", ["ret"])

    with subtest("Cancel and then approve an interactive screenshot"):
        portal_request("cancel", "Choose what to (capture|share)", ["esc"])
        portal_request("screenshot", "Choose what to (capture|share)", ["ret"])
        machine.copy_from_machine("/home/tester/capture.png")

    with subtest("Read a frame from the shared screen"):
        portal_request("screencast", "Choose what to share", ["ret"])
  '';
}
