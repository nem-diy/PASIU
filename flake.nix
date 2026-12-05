{
  description = "Pasiu photo layouts printing and scanning";
  inputs.nixpkgs.url = "github:NixOS/nixpkgs/9aa1957a97793db1ac0df0b9f6a9d1da286a24f9";

  outputs = { self, nixpkgs }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" ];
    in {
      packages = nixpkgs.lib.genAttrs systems (system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
          pasiu = pkgs.callPackage ./packaging/linux/pasiu.nix {};
        in { inherit pasiu; default = pasiu; });
    };
}
