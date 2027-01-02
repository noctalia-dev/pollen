packages:
{
  config,
  lib,
  pkgs,
  ...
}:
let
  dm = config.services.displayManager;
  cfg = dm.pollen-login;
  system = pkgs.stdenv.hostPlatform.system;
  toml = pkgs.formats.toml { };
  settings = lib.recursiveUpdate cfg.settings (
    lib.optionalAttrs (cfg.keyring != "system") { greeter.keyring = cfg.keyring; }
  );
in
{
  _class = "nixos";

  options.services.displayManager.pollen-login = {
    enable = lib.mkEnableOption "Pollen Login for installed Wayland sessions";
    package = lib.mkPackageOption packages.${system} "pollen-greeter" {
      pkgsText = "pollen.packages.${system}";
    };
    keyring = lib.mkOption {
      type = lib.types.enum [
        "system"
        "none"
        "gnome"
        "kwallet"
        "oo7"
      ];
      default = cfg.settings.greeter.keyring or "system";
      defaultText = lib.literalExpression ''cfg.settings.greeter.keyring or "system"'';
      description = ''
        Keyring to unlock through PAM on password sign-in. The system default
        follows the login service's GNOME Keyring setting. Choose none to
        disable the login manager's keyring hooks.
      '';
    };
    settings = lib.mkOption {
      type = toml.type;
      default = { };
      example.appearance.theme_mode = "light";
      description = "System-wide settings for `/etc/pollen-greeter/config.toml`.";
    };
  };

  config = lib.mkIf cfg.enable {
    assertions = [
      {
        assertion = (cfg.settings.greeter.keyring or cfg.keyring) == cfg.keyring;
        message = "Set the Pollen Login keyring only once or use the same value in settings.greeter.keyring.";
      }
      {
        assertion =
          !lib.any (
            service:
            service.enable
            && (service.name == "display-manager.service" || lib.elem "display-manager.service" service.aliases)
          ) (lib.attrValues (removeAttrs config.systemd.services [ "pollen-login" ]));
        message = "Disable your other display manager before enabling Pollen Login.";
      }
    ];

    services.xserver.displayManager.lightdm.enable = false;
    services.displayManager.enable = true;
    services.displayManager.pollen-login.settings = lib.mkIf (dm.defaultSession != null) {
      session.default = lib.mkDefault dm.defaultSession;
    };

    # Login discovers trusted session files in the system profile, outside the user's environment.
    environment.systemPackages = [
      cfg.package
      dm.sessionData.desktops
    ]
    ++ lib.optionals (cfg.keyring == "kwallet") [
      pkgs.kdePackages.kwallet
      pkgs.kdePackages.kwallet-pam
    ];
    environment.pathsToLink = [ "/share/wayland-sessions" ];
    environment.etc."pollen-greeter/config.toml" = lib.mkIf (settings != { }) {
      source = toml.generate "pollen-greeter-config.toml" settings;
      # The login manager refuses symlinks for this file.
      mode = "0644";
    };

    users.groups.pollen-greeter = { };
    users.users.pollen-greeter = {
      isSystemUser = true;
      group = "pollen-greeter";
      home = "/var/lib/pollen-greeter";
      createHome = true;
      homeMode = "0700";
    };

    security.pam.services.pollen-login-greeter.startSession = true;
    security.pam.services.pollen-login = {
      startSession = true;
      enableGnomeKeyring =
        if cfg.keyring == "system" then
          lib.mkDefault config.security.pam.services.login.enableGnomeKeyring
        else
          cfg.keyring == "gnome";
      kwallet.enable = lib.mkIf (cfg.keyring != "system") (cfg.keyring == "kwallet");
      oo7.enable = lib.mkIf (cfg.keyring != "system") (cfg.keyring == "oo7");
      rules.session.kwallet.settings = lib.mkIf (cfg.keyring == "kwallet") {
        auto_start = true;
        kwalletd = "${lib.getBin pkgs.kdePackages.kwallet}/bin/ksecretd";
      };
    };
    services.dbus.packages = [ cfg.package ];
    security.polkit.enable = true;

    systemd.packages = [
      cfg.package
    ]
    ++ lib.optional (cfg.keyring == "kwallet") pkgs.kdePackages.kwallet-pam;
    systemd.tmpfiles.packages = [ cfg.package ];
    systemd.defaultUnit = "graphical.target";
    # Keep tty1 reserved and the running session alive across nixos-rebuild switch.
    systemd.services."autovt@tty1".enable = false;
    systemd.services.pollen-login = {
      aliases = [ "display-manager.service" ];
      wantedBy = [ "graphical.target" ];
      wants = [ "systemd-user-sessions.service" ];
      restartIfChanged = false;
    };
  };
}
