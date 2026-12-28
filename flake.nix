{
  description = "CHIP-8 Emulator";

  inputs.nixpkgs.url = "github:nixos/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs }:
    let
      system = "x86_64-linux";
      pkgs = nixpkgs.legacyPackages.${system};
      chip8 = pkgs.stdenv.mkDerivation {
        pname = "chip8-emulator";
        version = "1.1.0";
        src = pkgs.lib.cleanSource self.outPath;
        nativeBuildInputs = with pkgs; [ cmake pkg-config qt6.wrapQtAppsHook ];
        buildInputs = with pkgs; [ SDL2 qt6.qtbase qt6.qtwayland ];
        cmakeFlags = [ "-DCHIP8_BUILD_TESTS=OFF" ];
        meta.mainProgram = "chip8";
      };
    in {
      packages.${system}.default = chip8;
      apps.${system}.default = {
        type = "app";
        program = "${chip8}/bin/chip8";
      };
      devShells.${system}.default = pkgs.mkShell {
        inputsFrom = [ chip8 ];
        packages = with pkgs; [ gcc clang-tools ];
        shellHook = ''
          export QT_PLUGIN_PATH="${pkgs.qt6.qtbase}/lib/qt-6/plugins:${pkgs.qt6.qtwayland}/lib/qt-6/plugins''${QT_PLUGIN_PATH:+:$QT_PLUGIN_PATH}"
        '';
      };
    };
}
