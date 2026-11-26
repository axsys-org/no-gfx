{
  lib,
  stdenv,
  cmake,
  ninja,
  apple-sdk_26,
  darwinMinVersionHook,
  vulkan-headers,
  vulkan-loader,

  # Checkout of sebbbi/NoGraphicsAPI and a label for it.
  upstreamSrc,
  upstreamRev ? "unknown",
  static ? false,
  # Also build libshrine_input_sdl, the SDL3 implementation of shrine/input.h.
  withShrineInput ? true,
  sdl3,
  # Also build libshrine_font_hb, the HarfBuzz implementation of shrine/font.h.
  withShrineFont ? true,
  pkg-config,
  harfbuzz,
  dejavu_fonts,
  inter,
  # Also build nogfx-text-demo. Its shader needs Xcode's Metal compiler, which lives outside the Nix
  # store (/usr/bin/xcrun plus the "Metal Toolchain" Xcode component), so this variant is impure: it
  # only builds on a Mac with that installed and the Nix sandbox off or relaxed.
  withDemo ? false,
  lohit-fonts,
}:

assert withDemo -> (stdenv.hostPlatform.isDarwin && withShrineFont && withShrineInput && !static);

let
  # nixpkgs builds HarfBuzz with -Dgpu=disabled, so libharfbuzz-gpu (hb-gpu.h) is missing. This is the
  # same derivation with only that switch flipped; it is built from source, not substituted.
  harfbuzzGpu = harfbuzz.overrideAttrs (old: {
    pname = "harfbuzz-gpu";
    mesonFlags = map (f: if f == "-Dgpu=disabled" then "-Dgpu=enabled" else f) old.mesonFlags;
  });
in

stdenv.mkDerivation {
  pname = if static then "nogfx-static" else if withDemo then "nogfx-demo" else "nogfx";
  __noChroot = withDemo;
  version = "0.1.0+${upstreamRev}";

  src = lib.fileset.toSource {
    root = ./.;
    fileset = lib.fileset.unions [
      ./CMakeLists.txt
      ./cmake
      ./include
      ./src
      ./examples
      ./tests
      ./demo
      ./tools
    ];
  };

  nativeBuildInputs = [
    cmake
    ninja
  ]
  ++ lib.optionals withShrineFont [ pkg-config ];

  buildInputs =
    lib.optionals stdenv.hostPlatform.isDarwin [
      # Metal 4 headers, and a deployment target the Metal backend accepts.
      apple-sdk_26
      (darwinMinVersionHook "26.0")
    ]
    ++ lib.optionals (!stdenv.hostPlatform.isDarwin) [
      vulkan-headers
      vulkan-loader
    ]
    # Private to the shared library; the static one hands it on (see below).
    ++ lib.optionals (withShrineFont && !static) [ harfbuzzGpu ];

  # A static libnogfx.a leaves the backend libraries to the consumer's final link, so the consumer
  # needs them too: libvulkan, or an SDK whose Metal.framework stubs contain the Metal 4 classes.
  propagatedBuildInputs =
    lib.optionals static (
      if stdenv.hostPlatform.isDarwin then
        [
          apple-sdk_26
          (darwinMinVersionHook "26.0")
        ]
      else
        [ vulkan-loader ]
    )
    # shrine/input_sdl.h includes SDL's headers, and shrine-input-sdl.pc requires sdl3.
    ++ lib.optionals withShrineInput [ sdl3 ]
    # libshrine_font_hb.a needs HarfBuzz at the consumer's final link.
    ++ lib.optionals (withShrineFont && static) [ harfbuzzGpu ];

  cmakeFlags = [
    (lib.cmakeFeature "NOGFX_UPSTREAM_DIR" "${upstreamSrc}")
    (lib.cmakeBool "BUILD_SHARED_LIBS" (!static))
    (lib.cmakeBool "NOGFX_BUILD_EXAMPLES" true)
    (lib.cmakeBool "NOGFX_BUILD_SHRINE_INPUT" withShrineInput)
    (lib.cmakeBool "NOGFX_BUILD_SHRINE_FONT" withShrineFont)
  ]
  ++ lib.optionals withShrineFont [
    (lib.cmakeFeature "SHRINE_TEST_FONT" "${dejavu_fonts.minimal}/share/fonts/truetype/DejaVuSans.ttf")
    (lib.cmakeFeature "SHRINE_TEST_VARIABLE_FONT" "${inter}/share/fonts/truetype/InterVariable.ttf")
  ]
  ++ [
    (lib.cmakeBool "NOGFX_BUILD_DEMO" withDemo)
  ]
  ++ lib.optionals withDemo [
    (lib.cmakeBool "NOGFX_DEMO_REQUIRE_SHADER" true)
    (lib.cmakeFeature "NOGFX_DEMO_FONT" "${dejavu_fonts.minimal}/share/fonts/truetype/DejaVuSans.ttf")
    (lib.cmakeFeature "NOGFX_DEMO_FONT_DEVANAGARI" "${lohit-fonts.devanagari}/share/fonts/truetype/Lohit-Devanagari.ttf")
  ];

  # Runs the C example; it reports "skipped" when the sandbox has no GPU.
  doCheck = true;

  meta = {
    description = "C bindings for NoGraphicsAPI, a minimal Metal 4 / Vulkan 1.4 graphics API";
    homepage = "https://github.com/sebbbi/NoGraphicsAPI";
    license = lib.licenses.mit;
    platforms = [
      "aarch64-darwin"
      "x86_64-linux"
    ];
  };
}
