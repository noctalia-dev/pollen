{
  description = "Pollen, a Linux desktop that's easy to learn and yours to shape";
  inputs.nixpkgs.url = "https://channels.nixos.org/nixos-unstable/nixexprs.tar.zst";
  outputs =
    { self, nixpkgs }:
    let
      eachSystem =
        f:
        nixpkgs.lib.genAttrs [ "x86_64-linux" "aarch64-linux" ] (
          system: f nixpkgs.legacyPackages.${system}
        );
      modulesFor = import ./packaging/nix/modules.nix self.packages;
    in
    {
      packages = eachSystem (pkgs: rec {
        pollen-toolkit = pkgs.callPackage ./packaging/nix/pollen-toolkit.nix { };
        umbriel = pkgs.callPackage ./packaging/nix/umbriel.nix {
          inherit pollen-toolkit;
          rev = self.shortRev or self.dirtyShortRev or "local";
        };
        xdg-desktop-portal-umbriel = pkgs.callPackage ./packaging/nix/xdg-desktop-portal-umbriel.nix {
          inherit pollen-toolkit;
        };
        pollen-calc = pkgs.callPackage ./packaging/nix/pollen-calc.nix { inherit pollen-toolkit; };
        luciole = pkgs.callPackage ./packaging/nix/luciole.nix { inherit pollen-toolkit; };
        pinentry-pollen = pkgs.callPackage ./packaging/nix/pinentry-pollen.nix {
          inherit pollen-toolkit;
          terminalPinentry = pkgs.pinentry-curses;
        };
        pollen-settings = pkgs.callPackage ./packaging/nix/pollen-settings.nix { inherit pollen-toolkit; };
        pollen-desktop = pkgs.callPackage ./packaging/nix/pollen-desktop.nix { inherit pollen-toolkit; };
        pollen-greeter = pkgs.callPackage ./packaging/nix/pollen-greeter.nix {
          inherit pollen-toolkit umbriel;
        };
        pollen-session = pkgs.callPackage ./packaging/nix/pollen-session.nix { inherit pollen-desktop; };
      });

      nixosModules.pollen-login = import ./packaging/nix/pollen-login.nix self.packages;
      homeModules = modulesFor "homeManager";
      hjemModules = modulesFor "hjem";

      devShells = eachSystem (
        pkgs:
        import ./packaging/nix/devshell.nix {
          inherit pkgs;
          packages = self.packages.${pkgs.stdenv.hostPlatform.system};
        }
      );
      formatter = eachSystem (pkgs: pkgs.nixfmt);
    };
}
