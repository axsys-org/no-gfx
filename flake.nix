{
  description = "nogfx - C bindings for sebbbi/NoGraphicsAPI (Metal 4 / Vulkan 1.4)";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixpkgs-unstable";

    # The wrapped C++ library. Pinned by flake.lock; bump with `nix flake update nogfx-src`.
    # The shim's static_asserts fail the build if an update changes a struct layout or enum value.
    nogfx-src = {
      url = "github:sebbbi/NoGraphicsAPI";
      flake = false;
    };
  };

  outputs =
    {
      self,
      nixpkgs,
      nogfx-src,
    }:
    let
      # Upstream supports x86-64 (Vulkan) and Apple ARM64 (Metal 4) only.
      systems = [
        "aarch64-darwin"
        "x86_64-linux"
      ];
      forAllSystems = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});

      mkNogfx =
        pkgs: args:
        pkgs.callPackage ./package.nix (
          {
            upstreamSrc = nogfx-src;
            upstreamRev = nogfx-src.shortRev or "unknown";
          }
          // args
        );
    in
    {
      overlays.default = final: _prev: {
        nogfx = mkNogfx final { };
        nogfx-static = mkNogfx final { static = true; };
      };

      packages = forAllSystems (pkgs: rec {
        nogfx = mkNogfx pkgs { };
        nogfx-static = mkNogfx pkgs { static = true; };
        default = nogfx;
      }
      // nixpkgs.lib.optionalAttrs pkgs.stdenv.hostPlatform.isDarwin {
        # Impure (needs Xcode's Metal Toolchain): see withDemo in package.nix. Not part of `default`.
        demo = mkNogfx pkgs { withDemo = true; };
      });

      apps = forAllSystems (
        pkgs:
        nixpkgs.lib.optionalAttrs pkgs.stdenv.hostPlatform.isDarwin {
          demo = {
            type = "app";
            program = "${self.packages.${pkgs.stdenv.hostPlatform.system}.demo}/bin/nogfx-text-demo";
          };
        }
      );

      checks = forAllSystems (
        pkgs:
        let
          # An out-of-tree consumer: plain C, found through pkg-config, linked by the C compiler driver.
          consumer =
            name: nogfx:
            pkgs.stdenv.mkDerivation {
              name = "nogfx-consumer-${name}";
              src = ./examples;
              nativeBuildInputs = [ pkgs.pkg-config ];
              buildInputs = [ nogfx ];
              buildPhase = ''
                runHook preBuild
                $CC -std=c99 -Wall -Wextra -Wpedantic -Werror headless.c \
                  $(pkg-config --cflags --libs nogfx) -o headless
                runHook postBuild
              '';
              doCheck = true;
              # 77 = no GPU device, which is the normal case inside the build sandbox.
              checkPhase = ''
                ./headless || [ $? -eq 77 ]
              '';
              installPhase = ''
                install -Dm755 headless $out/bin/nogfx-headless
              '';
            };
          # The same idea for shrine/input.h: built against the installed package through
          # pkg-config, then run headless on SDL's dummy video driver.
          shrineInput =
            name: nogfx:
            pkgs.stdenv.mkDerivation {
              name = "shrine-input-consumer-${name}";
              src = ./tests;
              nativeBuildInputs = [ pkgs.pkg-config ];
              buildInputs = [ nogfx ];
              buildPhase = ''
                runHook preBuild
                $CC -std=c11 -Wall -Wextra -Werror shrine_input_test.c \
                  $(pkg-config --cflags --libs shrine-input-sdl) -o shrine-input-test
                runHook postBuild
              '';
              doCheck = true;
              checkPhase = ''
                ./shrine-input-test
              '';
              installPhase = ''
                install -Dm755 shrine-input-test $out/bin/shrine-input-test
              '';
            };
          # And for shrine/font.h, against real fonts. The consumer sees no HarfBuzz headers.
          shrineFont =
            name: nogfx:
            pkgs.stdenv.mkDerivation {
              name = "shrine-font-consumer-${name}";
              src = ./tests;
              nativeBuildInputs = [ pkgs.pkg-config ];
              buildInputs = [ nogfx ];
              buildPhase = ''
                runHook preBuild
                $CC -std=c99 -Wall -Wextra -Wpedantic -Werror shrine_font_test.c \
                  $(pkg-config --cflags --libs shrine-font-hb) -o shrine-font-test
                runHook postBuild
              '';
              doCheck = true;
              checkPhase = ''
                SHRINE_TEST_FONT=${pkgs.dejavu_fonts.minimal}/share/fonts/truetype/DejaVuSans.ttf \
                SHRINE_TEST_VARIABLE_FONT=${pkgs.inter}/share/fonts/truetype/InterVariable.ttf \
                  ./shrine-font-test
              '';
              installPhase = ''
                install -Dm755 shrine-font-test $out/bin/shrine-font-test
              '';
            };
        in
        {
          shrine-font-shared = shrineFont "shared" self.packages.${pkgs.stdenv.hostPlatform.system}.nogfx;
          shrine-font-static = shrineFont "static" self.packages.${pkgs.stdenv.hostPlatform.system}.nogfx-static;
          shrine-input-shared = shrineInput "shared" self.packages.${pkgs.stdenv.hostPlatform.system}.nogfx;
          shrine-input-static = shrineInput "static" self.packages.${pkgs.stdenv.hostPlatform.system}.nogfx-static;
          consumer-shared = consumer "shared" self.packages.${pkgs.stdenv.hostPlatform.system}.nogfx;
          consumer-static = consumer "static" self.packages.${pkgs.stdenv.hostPlatform.system}.nogfx-static;
        }
      );

      devShells = forAllSystems (pkgs: {
        default = pkgs.mkShell {
          inputsFrom = [ self.packages.${pkgs.stdenv.hostPlatform.system}.nogfx ];
          packages = [ pkgs.pkg-config ];
          NOGFX_UPSTREAM_DIR = "${nogfx-src}";
          SHRINE_TEST_FONT = "${pkgs.dejavu_fonts.minimal}/share/fonts/truetype/DejaVuSans.ttf";
          SHRINE_TEST_VARIABLE_FONT = "${pkgs.inter}/share/fonts/truetype/InterVariable.ttf";
          NOGFX_DEMO_FONT = "${pkgs.dejavu_fonts.minimal}/share/fonts/truetype/DejaVuSans.ttf";
          NOGFX_DEMO_FONT_DEVANAGARI = "${pkgs.lohit-fonts.devanagari}/share/fonts/truetype/Lohit-Devanagari.ttf";
        };
      });

      formatter = forAllSystems (pkgs: pkgs.nixfmt-rfc-style);
    };
}
