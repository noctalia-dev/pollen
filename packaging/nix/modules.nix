packages: class:
let
  mkModule =
    name: title: package:
    {
      config,
      lib,
      pkgs,
      ...
    }:
    let
      cfg = config.programs.${name};
      system = pkgs.stdenv.hostPlatform.system;
      toml = pkgs.formats.toml { };
      file = "${name}-config.toml";
      files = lib.mkIf (cfg.settings != { }) {
        "${name}/config.toml".source =
          if builtins.isPath cfg.settings || lib.isStorePath cfg.settings then
            cfg.settings
          else if builtins.isString cfg.settings then
            pkgs.writeText file cfg.settings
          else
            toml.generate file cfg.settings;
      };
      install = lib.optional (cfg.package != null) cfg.package;
    in
    {
      _class = class;
      key = "${./modules.nix}:${class}:${name}";
      options.programs.${name} = {
        enable = lib.mkEnableOption title;
        package = lib.mkPackageOption packages.${system} package {
          nullable = true;
          pkgsText = "pollen.packages.${system}";
          extraDescription = "Set to null to manage settings only.";
        };
        settings = lib.mkOption {
          type = lib.types.oneOf [
            lib.types.str
            lib.types.path
            (lib.types.addCheck toml.type builtins.isAttrs)
          ];
          default = { };
          description = ''
            Base settings for ${title} as a Nix attribute set, TOML text or a file path.
            Leave empty to keep `$XDG_CONFIG_HOME/${name}/config.toml` unmanaged.
          '';
        };
      };

      config = lib.mkIf cfg.enable (
        if class == "homeManager" then
          {
            home.packages = install;
            xdg.configFile = files;
          }
        else
          {
            packages = install;
            xdg.config.files = files;
          }
      );
    };

  modules = {
    pollen = mkModule "pollen" "Pollen Desktop" "pollen-desktop";
    umbriel = mkModule "umbriel" "Umbriel" "umbriel";
    luciole = mkModule "luciole" "Luciole" "luciole";
  };
in
modules
// {
  default = {
    _class = class;
    imports = builtins.attrValues modules;
  };
}
