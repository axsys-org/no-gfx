# nogfx

C99 bindings for [sebbbi/NoGraphicsAPI](https://github.com/sebbbi/NoGraphicsAPI), packaged as a Nix flake.

NoGraphicsAPI is a C++20 library (Metal 4 on Apple platforms, Vulkan 1.4 elsewhere). `nogfx` compiles it
together with a thin `extern "C"` shim into a single `libnogfx` that exports only `nogfx_*` C symbols, so a
pure C library can include one header and link with the C compiler driver.

| Platform | Backend | Status |
| --- | --- | --- |
| `aarch64-darwin` (macOS 26+) | Metal 4 | built and run on a GPU |
| `x86_64-linux` | Vulkan 1.4 | evaluates; not yet built or run |

## Using it from a flake

```nix
{
  inputs.nogfx.url = "path:/path/to/no-gfx"; # or wherever this repo is hosted

  outputs = { nixpkgs, nogfx, ... }: {
    packages.aarch64-darwin.default =
      let pkgs = nixpkgs.legacyPackages.aarch64-darwin;
      in pkgs.stdenv.mkDerivation {
        name = "my-c-lib";
        src = ./.;
        nativeBuildInputs = [ pkgs.pkg-config ];
        buildInputs = [ nogfx.packages.aarch64-darwin.default ];
      };
  };
}
```

Outputs: `packages.{nogfx,nogfx-static,default}`, `overlays.default`, `devShells.default`, and
`checks.{consumer,shrine-input,shrine-font}-{shared,static}` (out-of-tree C programs built via pkg-config
against each package). `nogfx.override { withShrineInput = false; }` drops the SDL dependency and the input
library; `withShrineFont = false` drops HarfBuzz and the font library.

Then, in the consumer:

```sh
cc -std=c99 my.c $(pkg-config --cflags --libs nogfx)
```

or with CMake: `find_package(nogfx CONFIG REQUIRED)` and link `nogfx::nogfx`.

- `nogfx` is a shared library. Consumers need nothing but the C runtime.
- `nogfx-static` is `libnogfx.a`. The pkg-config file adds the C++ runtime and backend libraries, and on
  macOS the package propagates the macOS 26 SDK because the final link needs the Metal 4 class stubs.

## The API

[`include/nogfx/nogfx.h`](include/nogfx/nogfx.h) mirrors the upstream header one-to-one:
`gpu::create_device` is `nogfx_create_device`, `gpu::Format::rgba8_unorm` is `NOGFX_FORMAT_RGBA8_UNORM`,
`gpu::TextureDesc` is `nogfx_texture_desc`. Spans become a pointer field plus a count field.

Two things differ from the C++ API:

- **Defaults.** C has no default member initializers and `NOGFX_FORMAT_UNDEFINED` is not zero, so never
  zero-initialize a desc struct. Start from `nogfx_default_<struct>()` and override fields. Where C++ has a
  defaulted desc argument, the C function accepts `NULL`.
- **Default arguments** are spelled out (`instance_count`, `queue_index`, ...).

```c
#include <nogfx/nogfx.h>

nogfx_device_desc desc = nogfx_default_device_desc();
nogfx_device_init init = nogfx_create_device(&desc);
if (init.error != NOGFX_ERROR_NONE) { /* ... */ }
```

[`examples/headless.c`](examples/headless.c) is a complete program: device, GPU heap, command buffer,
submit, timeline wait.

Not wrapped: the optional `NoGraphicsAPIUtility` C++ helpers (allocators, upload queue, math). Shaders are
still written in Slang; upstream's `shader.slang` and `types.h` are installed under
`share/nogfx/shader/NoGraphicsAPI` (`pkg-config --variable=shaderdir nogfx`).

## shrine input

The package also ships `libshrine_input_sdl`: [`shrine/input.h`](include/shrine/input.h) (the host input
ABI, unchanged) implemented on SDL 3.4+. It is a separate library, so `libnogfx` never depends on SDL.

```sh
cc -std=c99 my.c $(pkg-config --cflags --libs shrine-input-sdl)
```

`shrine/input.h` has no way to create a host or name a surface, so
[`shrine/input_sdl.h`](include/shrine/input_sdl.h) adds that for the code that owns the SDL windows:

```c
SDL_Init(SDL_INIT_VIDEO);
SDL_Window *window = SDL_CreateWindow("app", 800, 600, SDL_WINDOW_HIGH_PIXEL_DENSITY);
si_host *host = si_sdl_create(SI_SDL_PUMP);        /* si_poll pumps SDL itself */
si_surface surface = si_sdl_attach(host, window);  /* queues the initial RESIZE */

si_batch batch = si_poll(host);
/* ... */
si_consume(host, batch.count);
```

With `SI_SDL_PUMP`, `si_poll` removes only the events it understands from SDL's queue; `SDL_EVENT_QUIT`,
gamepads and the rest stay for the application's own `SDL_PollEvent` loop. Without the flag the application
owns the loop and passes each event to `si_sdl_feed`. [`examples/input_events.c`](examples/input_events.c)
prints every event from a real window (built as `shrine_input_events`).

Where SDL provides less than the header describes, this is what the backend does:

| Area | Behaviour |
| --- | --- |
| Coordinates | Points are pixels divided by the display's content scale, so `width * scale` is the pixel size on every platform. |
| Pointers | Every pointer is bracketed by `ENTER`/`LEAVE`, touches included. `ENTER` is issued at the first positioned event, because SDL's enter events carry no position. Trackpad fingers and SDL's synthesized mouse-from-touch events are dropped. `SI_HOVER` means in range but not in contact (mouse with no buttons, pen tip up). Contact size is never reported. |
| Coalescing | Adjacent `MOVE`s of one pointer with unchanged buttons and modifiers merge; any other event in between stops the run. `si_raw_pointer` turns merging off. |
| Keys | `physical` is the HID usage for keyboard-page keys and the media/application keys SDL knows, else 0. `logical` is the unshifted layout character, or `SI_KEY_SPECIAL_BASE + (page << 16 \| usage)`. `SI_FN` is never set. `SI_KEY_CONSUMED_BY_TEXT` is inferred (see below). |
| Scroll | **macOS:** read from AppKit directly, because SDL drops what matters. Trackpad scrolls arrive as `SI_BEGIN` / `SI_UPDATE` / `SI_END` in exact `SI_POINTS`, and the system's inertia after the fingers lift arrives the same way with `momentum = 1`; a notched wheel is `SI_DISCRETE` in `SI_LINES`. For attached windows SDL never sees these events, so no `SDL_EVENT_MOUSE_WHEEL` is generated for them. **Elsewhere:** SDL's wheel events, always `SI_DISCRETE` in `SI_LINES`, with no phases or momentum. Never coalesced. The OS natural-scrolling setting is respected. |
| Gestures | Pinch only (`SI_TRANSFORM`, scale, no rotation or translation), centred on the mouse position. No swipes. |
| Text | SDL has no surrounding-text protocol, so the mirror lives in the backend: committed text is `SI_TEXT_REPLACE`, IME composition is `SI_TEXT_MARK` / `SI_TEXT_CANCEL`, and each advances the revision by one. Editing keys (Backspace, arrows, Return, Tab, Escape, undo/cut/copy/paste/select-all shortcuts) become `SI_TEXT_ACTION` and do not change the mirror; the consumer applies them and resets with a newer epoch. Return in a `SI_TEXT_MULTILINE` field inserts `"\n"`. `SI_TEXT_SELECT` and `SI_TEXT_UNMARK` are never produced. |
| Text options | `SI_KEYBOARD_URL` falls back to the default keyboard and `DECIMAL`/`PHONE` to the number keyboard. Prediction and spelling share one SDL switch. Glyph boxes in `si_text_layout` are ignored; the caret and viewport position the IME window. |
| On-screen keyboard | `si_text_keyboard` does nothing on platforms without one. |
| Clipboard | Synchronous in SDL, so the completion event is queued before the call returns. A read of a type the clipboard does not hold completes with `SI_UNSUPPORTED`. `text/plain` uses the platform's native text type. |
| Surface | `SUSPEND`/`RESUME` are application-wide in SDL and are sent to every surface. |
| Failure | If an allocation fails while queueing, `si_sdl_failed` turns nonzero and stays so. |

`SI_KEY_CONSUMED_BY_TEXT` is a guess, because SDL does not say which keys the text system took: it is set
while a text session is open and the key feeds a composition, becomes an editing action, or types a
character without Ctrl/Cmd held.

## shrine font

`libshrine_font_hb` implements [`shrine/font.h`](include/shrine/font.h) (unchanged) on HarfBuzz and its GPU
library (`hb-gpu.h`). HarfBuzz is a private dependency: consumers include only `shrine/font.h`.

```sh
cc -std=c99 my.c $(pkg-config --cflags --libs shrine-font-hb)
```

nixpkgs builds HarfBuzz with the GPU library disabled, so [`package.nix`](package.nix) overrides it with
`-Dgpu=enabled`. That HarfBuzz is compiled from source the first time (a few minutes); nothing else in
nixpkgs is rebuilt.

How the header maps onto HarfBuzz, and where this adapter had to choose:

| Call | Behaviour |
| --- | --- |
| `sf_build_id` | `shrine-font/<abi>.<impl> harfbuzz/<runtime version> hb-gpu`. |
| `sf_open_face` | Bytes are copied. Not a font: `SF_INVALID`. Index past the collection: `SF_RANGE`. |
| `sf_open_font` | `NULL` config means defaults. Variation axes the face lacks are ignored and values are clamped, as HarfBuzz does. |
| `sf_get_face_info` | Names are the English typographic family/subfamily, falling back to the legacy ones. `features` and `scripts` are the sorted union of GSUB and GPOS, and are OpenType tags (`latn`, `DFLT`), not ISO 15924. |
| `sf_face_coverage` | Clipped to Unicode scalars and merged. |
| `sf_face_table` | References HarfBuzz's table data without copying. A zero-length table is reported as absent. |
| `sf_font_metrics` | Optional metrics are present only when the font has them; nothing is synthesized. |
| Glyph ids | Any id at or past the glyph count is `SF_RANGE`. |
| `sf_map_glyphs` | Non-scalar input is `SF_INVALID` and writes nothing. |
| `sf_shape` | A script is required (`0` is `SF_INVALID`), because HarfBuzz would otherwise fall back to generic shaping silently. Only the range endpoints are checked for UTF-8 boundaries; malformed bytes elsewhere become U+FFFD, as in HarfBuzz. `SF_CLUSTER_*` map to HarfBuzz's monotone-graphemes, monotone-characters and characters levels. |
| `sf_outline` | Always `SF_NONZERO`. A glyph with no outline (bitmap or SVG only) is `SF_UNSUPPORTED`; an empty one, such as a space, succeeds with zero segments. |
| `sf_encode_glyphs` | One hb-gpu blob per glyph, copied into the result. `SF_PAINT` also accepts plain outline glyphs, as a single foreground-coloured layer. A glyph the renderer cannot express (no outline for coverage; bitmap/SVG or an unsupported paint for paint) is `SF_UNSUPPORTED`. |
| `sf_encode_path` | Non-zero fill only; `SF_EVENODD` is `SF_UNSUPPORTED`. Every contour must start with a move. |
| Coordinate range | hb-gpu stores coordinates as 16-bit values at 4 steps per unit, so anything beyond about ±8191 units is `SF_RANGE`. Encode at units-per-em scale and scale in the vertex shader. |
| `format_id` | `hb-gpu-draw/<version>/rgba16i` or `hb-gpu-paint/<version>/rgba16i`. The HarfBuzz version is part of the id because the blob layout is only promised to match its shaders within one release. |
| `shader_abi` | A short `key: value` text listing the entry points, atlas layout and blend mode. |
| `sf_shader_source` | The shared hb-gpu helpers followed by the renderer's code, for `SF_VERTEX` and `SF_FRAGMENT` in all four languages. No `main()`. `SF_COMPUTE`, `SF_SHADER_LIBRARY` and format ids from another build are `SF_UNSUPPORTED`. |

The shaders are GLSL/MSL/HLSL/WGSL source, while NoGraphicsAPI takes precompiled metallib or SPIR-V, so
rendering these blobs through `nogfx` needs a shader compile step that this package does not provide.

## Text demo

`nogfx-text-demo` shows English, Arabic and Hindi and lets you pan and zoom without limit. Glyphs are
never rasterized on the CPU: each is encoded once at font-unit scale, and the fragment shader evaluates
its curves per pixel, so the text stays sharp from thumbnail size to tens of thousands of times
magnification.

```sh
nix run .#demo
```

Scroll pans, pinch or Cmd/Ctrl + scroll zooms about the cursor, dragging pans, `+` `-` `0` zoom and reset,
and Esc quits.

- [`demo/demo.c`](demo/demo.c) is the application. It includes only `nogfx/nogfx.h`, `shrine/input.h`,
  `shrine/font.h` and the C library, and is compiled without SDL or HarfBuzz on its include path.
- [`demo/main_sdl.c`](demo/main_sdl.c) is the platform half. None of the three interfaces can open a
  window or create an input host, so this file does that with SDL and hands the results to `demo_run`.
- [`demo/text.metal`](demo/text.metal) is the shader: an instanced quad per glyph around HarfBuzz-GPU's
  coverage function, which reads the glyph atlas straight through a GPU pointer in the root struct.

**Requirements.** macOS only for now. NoGraphicsAPI accepts precompiled metallibs only, and those can only
be produced by Xcode's Metal compiler, a separate Xcode component:

```sh
xcodebuild -downloadComponent MetalToolchain
```

Without it the demo still compiles but has no shader to run, and `nix build .#demo` fails with that
message. Because the compiler lives outside the Nix store, the `demo` package is impure (`__noChroot`) and
is not part of the default package or the checks.

To check it unattended, `--selftest` feeds a short script of synthetic key, Cmd + wheel and drag events
through the normal input path, and `--snapshot` renders the final view offscreen through the same pipeline
and writes it as a PPM:

```sh
nix run .#demo -- --selftest --snapshot /tmp/demo.ppm
```

It prints the resulting view (`view: center=(293.872, 299.853) zoom=2.62550` for the built-in script).

Inertial scrolling is the system's own. SDL switches macOS scroll momentum off by default; creating the
input host switches it back on. On macOS the input library delivers the trackpad gesture and the
momentum that follows it as phased scroll events, and the demo applies continuous input (scroll,
momentum, pinch, drag) as it arrives, so the deceleration curve is Apple's rather than an imitation.

Stepped input (keys, a notched wheel) is eased over two short time-based stages so a step glides instead
of jumping. The same easing is added automatically, and only as much as needed, if continuous events
arrive less often than frames (for example 60 Hz input on a 120 Hz display), where applying them as
they come would make text alternate between jumping and standing still.

In a dev-shell build, point the binary at the build tree's shader:

```sh
./build/nogfx-text-demo --shader build/text.metallib --font "$NOGFX_DEMO_FONT" --font-devanagari "$NOGFX_DEMO_FONT_DEVANAGARI"
```

## How the wrapper stays correct

The C structs are layout-identical to the C++ ones and are passed through without copying.
[`src/nogfx.cpp`](src/nogfx.cpp) `static_assert`s the size, alignment and every field offset of every
struct, and the value of every enumerator, against upstream. Upstream is pinned in `flake.lock`; after

```sh
nix flake update nogfx-src
```

a changed layout or enum fails the build rather than miscompiling. New upstream functions need to be added
to the header and shim by hand.

## Developing

```sh
nix develop
```

```sh
cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build --output-on-failure
```

```sh
nix flake check -L
```

The dev shell sets `NOGFX_UPSTREAM_DIR` to the pinned upstream checkout. Outside Nix, pass
`-DNOGFX_UPSTREAM_DIR=/path/to/NoGraphicsAPI`. The `headless` test exits 77 (skipped) when no GPU device
is available.

## License

NoGraphicsAPI is MIT licensed (Copyright (c) 2026 Sebastian Aaltonen); its license and third-party notices
are installed under `share/doc/nogfx/NoGraphicsAPI`. This wrapper does not yet carry a license of its own.
