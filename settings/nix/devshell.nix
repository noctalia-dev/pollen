{ pkgs, pollen-settings }:
pkgs.mkShell {
  inputsFrom = [ pollen-settings ];
  packages = with pkgs; [ just meson ninja pkg-config llvmPackages_23.clang-tools nixfmt gdb ];
  shellHook = ''
    echo "Pollen settings dev shell | just --list"
  '';
}
