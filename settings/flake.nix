{
  description = "Pollen desktop settings — native Wayland UI prototype";
  inputs.nixpkgs.url = "https://channels.nixos.org/nixos-unstable/nixexprs.tar.zst";
  outputs = { self, nixpkgs }:
    let
      eachSystem = f: nixpkgs.lib.genAttrs [ "x86_64-linux" "aarch64-linux" ]
        (system: f nixpkgs.legacyPackages.${system});
    in {
      packages = eachSystem (pkgs: {
        default = pkgs.callPackage ./nix/package.nix { };
      });
      devShells = eachSystem (pkgs: {
        default = pkgs.callPackage ./nix/devshell.nix {
          pollen-settings = self.packages.${pkgs.stdenv.hostPlatform.system}.default;
        };
      });
      apps = eachSystem (pkgs: {
        default = {
          type = "app";
          program = nixpkgs.lib.getExe self.packages.${pkgs.stdenv.hostPlatform.system}.default;
          meta.description = "Launch Pollen Settings";
        };
      });
      formatter = eachSystem (pkgs: pkgs.nixfmt);
    };
}
