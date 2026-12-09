# Holocall Studio

Turn any portrait, photo, logo, or illustration into a Cyberpunk-style animated holocall or square holographic profile picture (`pfp`).

Holocall Studio runs **100% locally and offline** — no AI models, no cloud uploads, no accounts, and no telemetry. It is designed for **Linux Mint / Debian / Ubuntu** and includes three synchronized tools that produce identical results from the same seed and settings:

- **`holo_studio`** — a lightweight native C + GTK3 + Cairo standalone desktop application (~225 KB binary, ~30–50 MB RAM, 110+ FPS editing) with a Black Ops 2–style layered vector emblem editor (**924 symbols across 23 modular icon packs**: 755 **Human-made** open-licensed icons from Bootstrap Icons, Coolshapes, Azgaar's Armoria CC0, Game-icons.net, Cyber Icons, Phosphor Icons, Pixelarticons, Lucide Icons, and Kenney Game Icons + 169 **AI-generated** original packs, each visibly labeled `HUMAN` or `AI` with an `All | Human | AI` palette filter, plus custom text), live animated holocall preview, raw project save/load (`.holologo.json`), and instant PNG, GIF (~0.15s), and SVG export.
- **`studio.html`** — a single-file offline web studio with live animated preview, drag-and-drop loading, JSON preset save/load, and in-browser SVG, PNG, and GIF export.
- **`holocall.py`** — a zero-pip Python 3.8+ CLI for single-image rendering, preset overrides, and folder batch processing.

Supported input formats: **PNG, JPG/JPEG, GIF** (automatically extracts frame 0 of animated GIFs), **WEBP, and SVG**.

---

## Installation & Dependencies

No `pip` packages or `npm` installs are required.

| Component | Requirement | Needed For | Install (Linux Mint / Debian / Ubuntu) |
| --- | --- | --- | --- |
| **GTK3 dev headers** | `build-essential libgtk-3-dev` | Building the native standalone GUI (`holo_studio`) | `sudo apt install build-essential libgtk-3-dev` |
| **Browser** | Any modern browser (Firefox, Chromium, etc.) | `studio.html` (live preview + in-browser SVG, PNG, and GIF export via `file://`) | Already installed |
| **Python** | Python 3.8+ (standard library only) | `holocall.py` CLI and test suite | Already installed |
| **`rsvg-convert`** | `librsvg2-bin` | CLI **PNG** and **GIF** export only | `sudo apt install librsvg2-bin` |
| **`ffmpeg`** | `ffmpeg` | CLI **GIF** export only | `sudo apt install ffmpeg` |

To install both optional CLI rendering tools at once:

```bash
sudo apt install librsvg2-bin ffmpeg
```

> **Note:** CLI animated SVG output (`--formats svg`) works out of the box with **neither** `rsvg-convert` nor `ffmpeg` installed. Likewise, `studio.html` exports SVG, PNG, and GIF entirely inside the browser with zero external tools.

---

## Quick Start & Usage

### 1. Standalone Desktop Emblem Studio (`holo_studio`)

Build and launch the native C + GTK3 + Cairo logo studio on **Linux**:

```bash
make
./holo_studio
```

Build a standalone portable **Windows x64** bundle (`holo_studio.exe` + all GTK3/Cairo DLLs + `presets/`) inside an **MSYS2 UCRT64** shell:

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-gtk3 mingw-w64-ucrt-x86_64-pkgconf make zip
bash scripts/build_windows.sh
```

This outputs `dist/holo_studio-windows-x64.zip` (unzip and double-click `holo_studio.exe` on any Windows 10/11 PC — no installs needed; GIF export works via `ffmpeg.exe` if on `PATH` or automatically via the built-in pure-C GIF89a encoder). A GitHub Actions workflow is also included at `.github/workflows/build-windows.yml` to produce Windows builds automatically in CI.

Open an existing raw project directly from the command line:

```bash
./holo_studio my_emblem.holologo.json
```

Features:
- **Modular Icon Packs (`icon_packs/*.holopack.json`) & Per-Icon Provenance Labels**: **924 built-in vector symbols** packaged across **23 standalone JSON packs** — **14 human-made open-licensed packs** (**Shapes** via Bootstrap Icons MIT; **Geo Art** via Coolshapes MIT; **CK Shields** & **CK Crosses** via Azgaar's Armoria CC0 1.0; **Cyber UI** via `avastjs/cyber-icons` MIT; **Armory**, **Sci-Fi**, **Heraldry**, **Sacred**, & **Retro** via Game-icons.net CC BY 3.0; **Phosphor** MIT; **Pixel** via Pixelarticons MIT; **Lucide** ISC; **Kenney** CC0 1.0 — see `THIRD_PARTY_LICENSES.md`) and **9 original AI-generated packs** (**Common**, **Tech**, **Vapor**, **Cyber**, **Corps**, **Gangs**, **0-9**, **Crests**, **Regal**). Every icon displays a crisp `HUMAN` or `AI` corner badge and full license/author tooltip, with an **Origin: All | Human | AI** filter bar right above the palette. Import/export/toggle/remove packs from the **Import… / Export… / Packs…** bar or CLI flags (`--list-packs`, `--import-pack`, `--export-pack`, `--remove-pack`, `--packs-dir`), or convert any folder of SVGs with `python3 scripts/svg_to_holopack.py`.
- **Black Ops 2–style layered editing**: direct drag/resize/rotate handles on a 512×512 canvas, custom **Text** layers, Fixed Scale vs. Free Scale stretch, Flip H/V (`F`/`V`), Fill / Outline / Fill+Outline toggle (`O`), opacity, luminance & neon color swatches, snap-to-grid & center guides, PFP circular crop guide, layer stack reordering, duplicate (`Ctrl+D`), copy/paste, and 64-step Undo/Redo (`Ctrl+Z`/`Ctrl+Y`).
- **Live animated Holocall preview** sharing all 18 `holocall.py` / `presets/*.json` parameters.
- **Save/Load raw projects** (`.holologo.json`) and export **Static PNG** (holocall or raw transparent logo), **Animated GIF** (0.15s direct `ffmpeg` pipe with built-in pure-C GIF89a fallback), and **SVG** (raw vector logo or `holocall.py`-identical animated holocall SVG).

#### Creating & Sharing Custom Icon Packs (`.holopack.json`)

Every pack uses the `holocall_icon_pack_v1` JSON schema with normalized `[-100, +100]` SVG path coordinates (`M/L/H/V/C/S/Q/T/A/Z`) and explicit per-icon provenance (`"human"`, `"ai"`, or `"unknown"` — backward compatible with older packs that omit these fields):

```json
{
  "format": "holocall_icon_pack_v1",
  "id": "my_custom_pack",
  "name": "My Pack",
  "description": "Custom vector emblems",
  "author": "Your Name",
  "version": "1.0",
  "order": 200,
  "default_origin": "human",
  "license": "CC0 1.0",
  "source_url": "https://example.org/my-pack",
  "symbols": [
    {
      "id": "my_custom_bolt",
      "name": "Cyber Bolt",
      "fill_path": "M10,-90 L-45,5 L0,5 L-15,90 L45,-10 L0,-10 Z",
      "stroke_path": null,
      "default_stroke": 6.0,
      "default_outline": false,
      "origin": "human"
    }
  ]
}
```

Convert any folder of `.svg` files into a validated `.holopack.json` pack (zero pip packages):

```bash
python3 scripts/svg_to_holopack.py ./my_svgs/ -o my_pack.holopack.json \
  --id my_pack --name "My Pack" --author "Your Name" --license "CC0 1.0" --origin human
```

CLI pack management examples (`--list-packs` prints `id`, `name`, `count`, `builtin/custom`, `version`, `origin`, and `license`):

```bash
./holo_studio --list-packs
./holo_studio --export-pack common my_common_template.holopack.json
./holo_studio --import-pack my_custom_pack.holopack.json
./holo_studio --remove-pack my_custom_pack
```

### 2. Browser Studio (`studio.html`)

Double-click `studio.html` in your file manager, or launch it from a terminal:

```bash
xdg-open studio.html
```

Drop any image onto the sidebar dropzone (or click it to pick a file), adjust the layout, colors, and glitch controls in real time, and click **Export SVG**, **Export PNG**, or **Export GIF**. Settings auto-save in `localStorage`, and **Save Preset** / **Load Preset** read and write the exact same JSON preset files used by `holocall.py`.

### 3. Command Line (`holocall.py`)

Render a single image to `.svg`, `.png`, and `.gif` (default output is `<input_stem>_holocall.<ext>`):

```bash
python3 holocall.py face.jpg --name "JUDY ALVAREZ"
```

Render a frameless square profile picture (`pfp` layout) with `contain` fit so circular avatar crops never clip the subject:

```bash
python3 holocall.py logo.png --layout pfp --fit contain --formats png,gif
```

Use one of the included JSON presets and set a custom output base path (`-o`):

```bash
python3 holocall.py me.png --preset presets/arasaka_alert.json -o me_holo
```

Override specific fields from a preset on the command line (precedence is `DEFAULTS < preset JSON < CLI flags`):

```bash
python3 holocall.py me.png --preset presets/arasaka_alert.json --name "V" --signal 64 --seed 99
```

Export SVG only (works without `rsvg-convert` or `ffmpeg`):

```bash
python3 holocall.py face.jpg --formats svg
```

Batch-process every supported image in a folder into an output directory (`-o` defaults to the input folder if omitted):

```bash
python3 holocall.py ./portraits/ -o ./out/ --formats svg,png
```

### 4. Run the Test Suite

```bash
make test
make asan   # AddressSanitizer + UndefinedBehaviorSanitizer on C core
```

Or run each suite individually:

```bash
make test-c
python3 tests/test_holocall.py
python3 tests/test_logo_studio.py
node tests/test_studio_html.js
```

### 5. Included Presets (`presets/`)

All presets can be loaded in `holo_studio`, `studio.html`, or passed via `--preset`:

| Preset File | Layout | Palette (`color` / `accent`) | Style Notes |
| --- | --- | --- | --- |
| `presets/default_call.json` | `call` | `#5ef6ff` / `#ff5c5c` | Classic cyan incoming call (`UNKNOWN CALLER`, signal `87%`, 3 bands) |
| `presets/arasaka_alert.json` | `call` | `#ff4a68` / `#ffd75e` | High-contrast corporate crimson alert (`SABURO ARASAKA`, `PRIORITY CALL`, signal `96%`, 4 bands, glitch `28`) |
| `presets/netrunner_green.json` | `call` | `#3dff9a` / `#ff5c5c` | Heavy-static Blackwall breach green (`ALT CUNNINGHAM`, `DAEMON LINK`, signal `42%`, noise `0.5`, 5 bands, glitch `34`) |
| `presets/amber_fixer.json` | `call` | `#ffd75e` / `#5ef6ff` | Warm amber encrypted fixer line (`WAKAKO OKADA`, `ENCRYPTED LINE`, signal `74%`, subtle glitch `16`, 2 bands) |
| `presets/pfp_avatar.json` | `pfp` | `#5ef6ff` / `#ff5c5c` | Frameless 600×600 cyan square avatar (`glitch: 20`, 3 bands) |

---

## All Options Explained

### Effect, Layout, and Output Options

These 18 keys are shared between `holocall.py`, `studio.html`, and JSON preset files:

| JSON Key | CLI Flag | Default | Description |
| --- | --- | --- | --- |
| `layout` | `--layout` | `"call"` | `"call"` (600×720 framed incoming call UI) or `"pfp"` (600×600 frameless square avatar). |
| `name` | `--name` | `"UNKNOWN CALLER"` | Caller name displayed under the header (`call` layout only). |
| `header` | `--header` | `"INCOMING CALL"` | Small top-left status label above the caller name (`call` layout only). |
| `footer` | `--footer` | `"ENCRYPTED // NC-NET"` | Bottom-left label below the hologram window (`call` layout only). |
| `signal` | `--signal` | `87` | Signal percentage (`0`–`100`); controls the 4 signal bars and `SIGNAL N%` label (`call` layout only). |
| `color` | `--color` | `"#5ef6ff"` | Primary hologram tint color as `#RGB` or `#RRGGBB` hex. |
| `accent` | `--accent` | `"#ff5c5c"` | Frame corner brackets, header, signal bars, and accent bar color hex (`call` layout only). |
| `fit` | `--fit` | `"cover"` | `"cover"` (`slice`) crops to fill the frame; `"contain"` (`meet`) fits the entire image inside. With `pfp` + `contain`, fits into a 424×424 inscribed square so round avatar masks won't clip the subject. |
| `contrast` | `--contrast` | `1.3` | Linear RGB contrast multiplier applied before luminance mapping. |
| `glow` | `--glow` | `3.0` | Gaussian blur radius (`stdDeviation`) for the hologram bloom; `0` disables glow. |
| `chroma` | `--chroma` | `5.0` | Horizontal chromatic aberration offset in px (`-chroma` red, `+chroma` blue); `0` disables the split. |
| `glitch` | `--glitch` | `22` | Maximum horizontal displacement (in px) for glitch band jumps. |
| `bands` | `--bands` | `3` | Number of horizontal glitch slices clipped across the hologram window (`0` disables bands). |
| `noise` | `--noise` | `0.35` | Opacity of the hologram-tinted fractal static noise overlay (`0`–`1`; `0` disables noise). |
| `seed` | `--seed` | `7` | Integer PRNG seed for deterministic glitch bands, flicker sequence, and noise pattern. |
| `size` | `--size` | `1024` | Output width in px for rendered PNGs (height scales with layout aspect ratio). |
| `gif_size` | `--gif-size` | `400` | Output width in px for rendered GIFs (height scales with layout aspect ratio). |
| `fps` | `--fps` | `12` | Frame rate for animated GIFs (total frames = `round(4.0 * fps)`). |

### CLI-Only Arguments (`holocall.py`)

- `image` *(positional)* — Path to an input image file, or a folder for batch mode.
- `-o`, `--out` — Output base path without extension for a single image (default: `<input_stem>_holocall`), or output directory in batch mode (default: the input folder).
- `--formats` — Comma-separated list of formats to export from `svg,png,gif` (default: `svg,png,gif`).
- `--preset` — Path to a JSON preset file. Any explicit CLI flags override values from the preset.

---

## How It Works

Both `holocall.py` and `studio.html` build the same self-contained SVG document, making it easy to inspect or customize the visual pipeline directly in the source.

### 1. SVG Filter Chain (`tint_filter` / `tintFilter`)

Each hologram tint filter (`#tMain`, `#tRed`, `#tBlue`) processes the embedded source image in sRGB through four stages:

1. **`feComponentTransfer`** — boosts or reduces contrast on each RGB channel using a linear transfer function (`slope = contrast`, `intercept = (1 - contrast) / 2`).
2. **`feColorMatrix`** — converts the contrasted image to grayscale using Rec.709 luminance weights `(0.2126, 0.7152, 0.0722)` with a `1.3` gain, tinting RGB to the target color while driving the alpha channel from luminance (`1.6 * luminance + 0.06`) so dark shadows become translucent over the `#03141c` → `#010609` backdrop.
3. **`feComposite operator="in"`** — masks the tinted result with `SourceAlpha` so transparent PNG/SVG backgrounds stay clean.
4. **`feGaussianBlur` + `feMerge`** — when `glow > 0` (used on `#tMain`, omitted on `#tRed`/`#tBlue`), blurs the masked hologram by `stdDeviation = glow` and merges the bloom underneath the sharp layer.

### 2. Chromatic Aberration Stack (`#holo`)

The reusable `#holo` group layers three `<use href="#src">` copies:

- `#tRed` (`rgb(1.0, 0.15, 0.25)`) translated `-chroma` px horizontally at `50%` opacity
- `#tBlue` (`rgb(0.2, 0.35, 1.0)`) translated `+chroma` px horizontally at `50%` opacity
- `#tMain` centered on top at full opacity

### 3. Animations & Surface Overlays

Inside the clipped hologram window (`#box`), layers are stacked in order:

- **Stepped flicker**: a 10-step opacity table `[1, 1, 0.9, 1, 1, 0.65, 1, 0.95, 1, 1]` shuffled by the PRNG and cycled every `2.0s` with `<animate calcMode="discrete">`.
- **Glitch bands**: `bands` horizontal `<clipPath>` strips (each 3%–12% of the window height). Each strip first draws a solid dark backing rectangle (`#02090d`) so the unshifted portrait does not ghost behind the jump, then translates `#holo` sideways in discrete steps (`<animateTransform type="translate" calcMode="discrete">`).
- **Rolling scan bar**: a 40 px tall translucent (`opacity="0.09"`) hologram-colored bar that sweeps continuously from top to bottom once per `4.0s` loop (omitted in still PNG exports).
- **Scanlines (`#scan`)**: a repeating 4×4 px SVG `<pattern>` combining a 1 px tinted highlight (`opacity="0.07"`) and a 2 px dark line (`opacity="0.32"`).
- **Fractal static noise (`#noise`)**: `<feTurbulence type="fractalNoise" baseFrequency="0.85" numOctaves="1">` recolored to the hologram tint via `feColorMatrix` and composited at `opacity = noise`.
- **Radial vignette (`#vig`)**: a radial gradient fading from transparent at 55% radius to `75%` black at the edges.

When exporting animated SVG, `build_svg` emits SMIL `<animate>` / `<animateTransform>` elements (`t=None`). When rasterizing PNG or GIF frames, passing `t=<seconds>` evaluates the discrete keyframes and scan-bar position directly to produce an exact static frame.

### 4. Seamless 4-Second Master Loop & Shared `Mulberry32` PRNG

- **Master loop (`LOOP = 4.0`)**: glitch band durations are chosen from `(0.8, 1.0, 2.0)` seconds, flicker runs on a `2.0s` cycle, and the rolling scan bar takes `4.0s`. Because every duration divides `4.0` evenly, animated GIFs wrap seamlessly from the last frame back to frame 0.
- **Deterministic `Mulberry32`**: both `holocall.py` and `studio.html` implement the same 32-bit `Mulberry32` PRNG and Fisher-Yates sampling/shuffling routines. Passing the same `seed` and options yields the exact same band heights, vertical positions, jump offsets, durations, and flicker sequence in both tools.

### 5. GIF Optimization

- **CLI (`holocall.py`)**: rasterizes `round(4.0 * fps)` frames with `rsvg-convert` at `gif_size` width, then encodes via `ffmpeg` using a two-pass filter graph:
  `palettegen=max_colors=64:stats_mode=diff` followed by `paletteuse=dither=bayer:bayer_scale=5:diff_mode=rectangle`.
- **Browser (`studio.html`)**: rasterizes frames to an offscreen `<canvas>` and encodes GIF89a in pure JavaScript using a 63-color global median-cut palette (index `63` reserved for transparency), 4×4 Bayer ordered dithering with a 5-5-5 RGB lookup cache, tight per-frame diff bounding rectangles (marking unchanged pixels transparent), and LZW compression.
- **Noise seed stepping**: in both pipelines, the `feTurbulence` noise seed advances as `seed + floor(frame_index / 10)` (once every 10 frames), keeping subtle static shimmer while allowing diff-rectangle compression to keep GIF file sizes compact.
