{
  description = "ReSettlered IV: Die Siedler IV Gold as a native program (bring your own GOG copy)";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs =
    { self, nixpkgs }:
    let
      systems = [
        "x86_64-linux"
        "aarch64-linux"
      ];
      forAll = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});
      rev = self.shortRev or self.dirtyShortRev or "dev";
      app = pkg: name: {
        type = "app";
        program = "${pkg}/bin/${name}";
        meta.description = "ReSettlered IV: ${name}";
      };
    in
    {
      packages = forAll (pkgs: rec {
        resettlered4 = pkgs.callPackage ./nix/package.nix {
          inherit rev;
          revTime = self.lastModified or 0;
        };
        default = resettlered4;
      });

      # nix run: the launcher window; .#setup GAME, then .#play
      apps = forAll (
        pkgs:
        let
          pkg = self.packages.${pkgs.stdenv.hostPlatform.system}.default;
        in
        {
          default = app pkg "resettlered4";
          setup = app pkg "resettlered4-setup";
          play = app pkg "resettlered4-play";
        }
      );

      # nix develop: what docs/development.md lists for Linux
      devShells = forAll (pkgs: {
        default = pkgs.mkShell {
          inputsFrom = [ self.packages.${pkgs.stdenv.hostPlatform.system}.default ];
          packages = with pkgs; [
            gnumake
            git
            gdb
            patchelf
            shaderc
            spirv-cross
            (python3.withPackages (p: [
              p.pefile
              p.capstone
              p.pillow
            ]))
          ];
        };
      });

      homeManagerModules = rec {
        resettlered4 = import ./nix/hm-module.nix self;
        default = resettlered4;
      };

      formatter = forAll (pkgs: pkgs.nixfmt);
    };
}
