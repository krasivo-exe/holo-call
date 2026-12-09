#!/usr/bin/env python3
"""holocall.py - turn any image into a Cyberpunk-style holocall portrait.

Outputs an animated SVG, a still PNG, and an animated GIF.
Uses Python 3.8+ standard library only (no pip packages needed).

Optional external tools (Linux Mint / Debian / Ubuntu):
  rsvg-convert   for PNG and GIF   (sudo apt install librsvg2-bin)
  ffmpeg         for GIF           (sudo apt install ffmpeg)

SVG output works with neither installed.

Examples:
  python3 holocall.py face.jpg --name "JUDY ALVAREZ"
  python3 holocall.py logo.png --layout pfp --formats png,gif
  python3 holocall.py me.png --preset presets/arasaka_alert.json -o me_holo
  python3 holocall.py ./portraits/ -o ./out/ --formats svg,png
"""
import argparse
import base64
import json
import math
import mimetypes
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
from html import escape
from types import SimpleNamespace

MAX_INPUT_BYTES = 50 * 1024 * 1024
HEX_COLOR_RE = re.compile(r"^#?(?:[0-9a-fA-F]{3}|[0-9a-fA-F]{6})$")


# ============================================================================
# Shared effect parameters, layouts, and deterministic PRNG (matches studio.html)
# ============================================================================

LOOP = 4.0  # seconds; every animation duration divides this so GIFs loop seamlessly
DURS = (0.8, 1.0, 2.0, 4.0)

LAYOUTS = {
    "call": {"W": 600, "H": 720, "box": (92, 120, 416, 510)},
    "pfp": {"W": 600, "H": 600, "box": (0, 0, 600, 600)},
}

# Safe inscribed square inside a 600px centered circle (424 * sqrt(2) ~= 599.6)
# Used when layout=="pfp" and fit=="contain" so round avatar crops never clip the subject.
PFP_CIRCLE_BOX = (88, 88, 424, 424)

FONT = "'Rajdhani','Orbitron','Arial Narrow',sans-serif"

DEFAULTS = {
    "layout": "call",
    "name": "UNKNOWN CALLER",
    "header": "INCOMING CALL",
    "footer": "ENCRYPTED // NC-NET",
    "signal": 87,
    "color": "#5ef6ff",
    "accent": "#ff5c5c",
    "fit": "cover",
    "contrast": 1.3,
    "glow": 3.0,
    "chroma": 5.0,
    "glitch": 22,
    "bands": 3,
    "noise": 0.35,
    "seed": 7,
    "size": 1024,
    "gif_size": 400,
    "fps": 12,
}

OPTION_TYPES = {
    "layout": str,
    "name": str,
    "header": str,
    "footer": str,
    "signal": int,
    "color": str,
    "accent": str,
    "fit": str,
    "contrast": float,
    "glow": float,
    "chroma": float,
    "glitch": int,
    "bands": int,
    "noise": float,
    "seed": int,
    "size": int,
    "gif_size": int,
    "fps": int,
}

SUPPORTED_EXTS = {
    ".png": "image/png",
    ".jpg": "image/jpeg",
    ".jpeg": "image/jpeg",
    ".gif": "image/gif",
    ".webp": "image/webp",
    ".svg": "image/svg+xml",
}


class Mulberry32:
    """Deterministic 32-bit PRNG matching the JavaScript implementation in studio.html."""

    def __init__(self, seed):
        self.state = int(seed) & 0xFFFFFFFF

    def rand(self):
        """Return a float in [0.0, 1.0)."""
        self.state = (self.state + 0x6D2B79F5) & 0xFFFFFFFF
        a = self.state
        t = ((a ^ (a >> 15)) * (1 | a)) & 0xFFFFFFFF
        u = ((t ^ (t >> 7)) * (61 | t)) & 0xFFFFFFFF
        t = (((t + u) & 0xFFFFFFFF) ^ t) & 0xFFFFFFFF
        return ((t ^ (t >> 14)) & 0xFFFFFFFF) / 4294967296.0

    def randint(self, lo, hi):
        """Return an integer N such that lo <= N <= hi."""
        return lo + int(self.rand() * (hi - lo + 1))

    def choice(self, seq):
        """Pick one element from a non-empty sequence."""
        return seq[int(self.rand() * len(seq))]

    def sample(self, seq, k):
        """Pick k distinct elements using partial Fisher-Yates (matches studio.html)."""
        pool = list(seq)
        n = len(pool)
        for i in range(k):
            j = i + int(self.rand() * (n - i))
            pool[i], pool[j] = pool[j], pool[i]
        return pool[:k]

    def shuffle(self, arr):
        """Shuffle list in place using Fisher-Yates (matches studio.html)."""
        for i in range(len(arr) - 1, 0, -1):
            j = int(self.rand() * (i + 1))
            arr[i], arr[j] = arr[j], arr[i]
        return arr


def make_plan(o, box):
    """Build all seeded random choices once so SVG, PNG, GIF, and studio.html agree."""
    rng = Mulberry32(o.seed)
    bx, by, bw, bh = box
    bands = []
    num_bands = max(0, min(10, int(o.bands)))
    glitch_max = max(0, min(200, int(o.glitch)))
    for _ in range(num_bands):
        h = rng.randint(int(bh * 0.03), int(bh * 0.12))
        y = rng.randint(by, by + bh - h)
        n = rng.randint(4, 8)
        vals = [0] * n
        for i in rng.sample(range(1, n), min(2, n - 1)):
            sign = rng.choice((-1, 1))
            mag = rng.randint(max(3, glitch_max // 3), max(4, glitch_max)) if glitch_max > 0 else 0
            vals[i] = sign * mag
        bands.append({"y": y, "h": h, "vals": vals, "dur": rng.choice(DURS[:3])})

    flicker = [1, 1, 0.9, 1, 1, 0.65, 1, 0.95, 1, 1]
    rng.shuffle(flicker)
    return {"bands": bands, "flicker": flicker, "flicker_dur": 2.0}


def discrete(vals, dur, t):
    """Evaluate a discrete (stepped) keyframe list at time t seconds."""
    m = t % dur
    return vals[int((m / dur) * len(vals)) % len(vals)]


# ============================================================================
# Color & SVG filter helpers
# ============================================================================

def normalize_hex(h):
    """Strictly validate and normalize #RGB or #RRGGBB to lowercase #rrggbb."""
    raw = str(h).strip()
    if not HEX_COLOR_RE.fullmatch(raw):
        raise ValueError(f"invalid hex color: {raw!r}")
    body = raw.lstrip("#").lower()
    if len(body) == 3:
        body = "".join(c * 2 for c in body)
    return f"#{body}"


def hex_rgb(h):
    """Parse #RGB or #RRGGBB into a normalized (r, g, b) tuple in [0, 1]."""
    body = normalize_hex(h)[1:]
    return tuple(int(body[i:i + 2], 16) / 255.0 for i in (0, 2, 4))


def rgb_css(rgb):
    """Format normalized (r, g, b) tuple as rgb(R,G,B)."""
    r, g, b = rgb
    return f"rgb({round(r * 255)},{round(g * 255)},{round(b * 255)})"


def tint_filter(fid, rgb, contrast, glow, comment=""):
    """Build an SVG filter that boosts contrast, maps luminance to one hologram color,
    makes dark pixels transparent, preserves source alpha, and optionally adds glow."""
    lw = (0.2126, 0.7152, 0.0722)  # Rec.709 luminance weights
    gain = 1.3
    rows = [" ".join(f"{c * w * gain:.4f}" for w in lw) + " 0 0" for c in rgb]
    # Alpha row: bright areas become opaque, dark areas become transparent so background shows through
    rows.append(" ".join(f"{w * 1.6:.4f}" for w in lw) + " 0 0.06")
    inter = (1.0 - contrast) / 2.0
    funcs = "".join(
        f'<feFunc{ch} type="linear" slope="{contrast:g}" intercept="{inter:.3f}"/>' for ch in "RGB"
    )
    glow_xml = (
        f'<feGaussianBlur in="m" stdDeviation="{glow:g}" result="b"/>'
        '<feMerge><feMergeNode in="b"/><feMergeNode in="m"/></feMerge>'
        if glow > 0 else ""
    )
    note = f"<!-- {comment} -->\n" if comment else ""
    return (
        f'{note}<filter id="{fid}" x="-5%" y="-5%" width="110%" height="110%" '
        f'color-interpolation-filters="sRGB">'
        f'<feComponentTransfer in="SourceGraphic" result="c">{funcs}</feComponentTransfer>'
        f'<feColorMatrix in="c" type="matrix" values="{"  ".join(rows)}" result="t"/>'
        f'<feComposite in="t" in2="SourceAlpha" operator="in" result="m"/>'
        f"{glow_xml}</filter>"
    )


def build_svg(o, img_href, mime=None, t=None, noise_seed=None, show_scan=True):
    """Build the holocall SVG.
    t=None produces an SMIL-animated SVG; t=<seconds> produces a static frame at time t."""
    L = LAYOUTS[o.layout]
    W, H = L["W"], L["H"]
    bx, by, bw, bh = L["box"]
    if o.layout == "pfp" and o.fit == "contain":
        ix, iy, iw, ih = PFP_CIRCLE_BOX
    else:
        ix, iy, iw, ih = bx, by, bw, bh

    plan = make_plan(o, L["box"])
    holo = hex_rgb(o.color)
    holo_css = rgb_css(holo)
    accent = escape(normalize_hex(o.accent), quote=True)
    safe_href = escape(str(img_href), quote=True)
    animated = t is None
    fit = "slice" if o.fit == "cover" else "meet"
    ca = max(0.0, min(20.0, float(o.chroma)))
    nseed = noise_seed if noise_seed is not None else int(o.seed)
    signal = max(0, min(100, int(o.signal)))

    p = []
    p.append(
        f'<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" '
        f'viewBox="0 0 {W} {H}" width="{W}" height="{H}">'
    )

    # ---------- defs ----------
    p.append("<defs>")
    p.append(
        f'<image id="src" x="{ix}" y="{iy}" width="{iw}" height="{ih}" '
        f'preserveAspectRatio="xMidYMid {fit}" href="{safe_href}" xlink:href="{safe_href}"/>'
    )
    p.append(tint_filter(
        "tMain", holo, o.contrast, o.glow,
        "Main hologram tint: linear contrast -> luminance-to-color matrix -> mask by source alpha -> soft blur glow"
    ))
    p.append(tint_filter(
        "tRed", (1.0, 0.15, 0.25), o.contrast, 0,
        "Chromatic split (left/red channel copy, no blur)"
    ))
    p.append(tint_filter(
        "tBlue", (0.2, 0.35, 1.0), o.contrast, 0,
        "Chromatic split (right/blue channel copy, no blur)"
    ))
    p.append(f'<clipPath id="box"><rect x="{bx}" y="{by}" width="{bw}" height="{bh}"/></clipPath>')
    for i, b in enumerate(plan["bands"]):
        p.append(f'<clipPath id="band{i}"><rect x="{bx}" y="{b["y"]}" width="{bw}" height="{b["h"]}"/></clipPath>')

    hr, hg, hb = holo
    # 4px scanline pattern: 1px faint hologram-tinted line + 2px dark gap
    p.append(
        '<!-- Scanlines: repeating 4px tile (1px tinted highlight + 2px dark line) -->\n'
        '<pattern id="scan" width="4" height="4" patternUnits="userSpaceOnUse">'
        f'<rect width="4" height="1" fill="{holo_css}" opacity="0.07"/>'
        '<rect y="2" width="4" height="2" fill="#000" opacity="0.32"/></pattern>'
    )
    # Fractal noise tinted to hologram color
    p.append(
        '<!-- Static noise: fractalNoise mapped to the hologram color via feColorMatrix -->\n'
        f'<filter id="noise" x="0" y="0" width="100%" height="100%">'
        f'<feTurbulence type="fractalNoise" baseFrequency="0.85" numOctaves="1" seed="{nseed}"/>'
        f'<feColorMatrix type="matrix" values="0 0 0 0 {hr:.3f}  0 0 0 0 {hg:.3f}  0 0 0 0 {hb:.3f}  1.2 0 0 0 -0.45"/>'
        "</filter>"
    )
    p.append(
        '<radialGradient id="vig" cx="50%" cy="50%" r="70%">'
        '<stop offset="55%" stop-color="#000" stop-opacity="0"/>'
        '<stop offset="100%" stop-color="#000" stop-opacity="0.75"/></radialGradient>'
    )
    p.append(
        '<linearGradient id="bg" x1="0" y1="0" x2="0" y2="1">'
        '<stop offset="0" stop-color="#03141c"/><stop offset="1" stop-color="#010609"/></linearGradient>'
    )

    # Reusable hologram stack: red/blue chromatic split under sharp + glowing main layer
    p.append('<!-- Hologram stack: red shifted left, blue shifted right, main tinted layer on top -->')
    p.append('<g id="holo">')
    if ca > 0:
        p.append(f'<use href="#src" xlink:href="#src" filter="url(#tRed)" opacity="0.5" transform="translate({-ca:g},0)"/>')
        p.append(f'<use href="#src" xlink:href="#src" filter="url(#tBlue)" opacity="0.5" transform="translate({ca:g},0)"/>')
    p.append('<use href="#src" xlink:href="#src" filter="url(#tMain)"/>')
    p.append("</g>")
    p.append("</defs>")

    # ---------- background ----------
    p.append(f'<rect width="{W}" height="{H}" fill="#05080c"/>')

    # ---------- hologram window ----------
    p.append('<g clip-path="url(#box)">')
    p.append(f'<rect x="{bx}" y="{by}" width="{bw}" height="{bh}" fill="url(#bg)"/>')

    # Stepped flicker over the hologram + glitch bands
    fl = plan["flicker"]
    if animated:
        p.append("<g>")
        p.append(
            f'<animate attributeName="opacity" values="{";".join(map(str, fl))}" '
            f'dur="{plan["flicker_dur"]:g}s" calcMode="discrete" repeatCount="indefinite"/>'
        )
    else:
        p.append(f'<g opacity="{discrete(fl, plan["flicker_dur"], t)}">')

    p.append('<use href="#holo" xlink:href="#holo"/>')
    for i, b in enumerate(plan["bands"]):
        p.append(f'<g clip-path="url(#band{i})">')
        # Dark backing prevents seeing a doubled image when the strip jumps sideways
        p.append(f'<rect x="{bx}" y="{b["y"]}" width="{bw}" height="{b["h"]}" fill="#02090d"/>')
        if animated:
            vals = ";".join(f"{v} 0" for v in b["vals"])
            p.append(
                '<use href="#holo" xlink:href="#holo">'
                f'<animateTransform attributeName="transform" type="translate" values="{vals}" '
                f'dur="{b["dur"]:g}s" calcMode="discrete" repeatCount="indefinite"/></use>'
            )
        else:
            dx = discrete(b["vals"], b["dur"], t)
            p.append(f'<use href="#holo" xlink:href="#holo" transform="translate({dx},0)"/>')
        p.append("</g>")
    p.append("</g>")

    # Rolling 40px scan bar (moves top to bottom once per 4s master loop)
    if show_scan:
        y0, y1 = by - 40, by + bh
        fill = f'fill="{holo_css}" opacity="0.09"'
        if animated:
            p.append(
                f'<rect x="{bx}" y="{y0}" width="{bw}" height="40" {fill}>'
                f'<animate attributeName="y" values="{y0};{y1}" dur="{LOOP:g}s" repeatCount="indefinite"/></rect>'
            )
        else:
            y = y0 + (y1 - y0) * ((t % LOOP) / LOOP)
            p.append(f'<rect x="{bx}" y="{y:.1f}" width="{bw}" height="40" {fill}/>')

    p.append(f'<rect x="{bx}" y="{by}" width="{bw}" height="{bh}" fill="url(#scan)"/>')
    if o.noise > 0:
        p.append(f'<rect x="{bx}" y="{by}" width="{bw}" height="{bh}" filter="url(#noise)" opacity="{o.noise:g}"/>')
    p.append(f'<rect x="{bx}" y="{by}" width="{bw}" height="{bh}" fill="url(#vig)"/>')
    p.append("</g>")

    # ---------- call frame ----------
    if o.layout == "call":
        p.append(
            f'<rect x="{bx}" y="{by}" width="{bw}" height="{bh}" fill="none" '
            f'stroke="{holo_css}" stroke-opacity="0.35"/>'
        )
        r, bb = bx + bw, by + bh
        p.append(f'<g stroke="{accent}" stroke-width="3" fill="none">')
        p.append(f'<path d="M{bx},{by+20} V{by} H{bx+20}"/><path d="M{r-20},{by} H{r} V{by+20}"/>')
        p.append(f'<path d="M{bx},{bb-20} V{bb} H{bx+20}"/><path d="M{r-20},{bb} H{r} V{bb-20}"/>')
        p.append("</g>")
        p.append(f'<g font-family="{FONT}" font-weight="bold">')
        p.append(f'<text x="{bx}" y="62" font-size="14" letter-spacing="4" fill="{accent}">{escape(o.header)}</text>')
        p.append(
            f'<text x="{bx}" y="98" font-size="30" letter-spacing="3" '
            f'fill="{holo_css}">{escape(o.name)}</text>'
        )
        p.append("</g>")
        # 4 signal bars filled according to signal percent
        filled = max(0, min(4, math.ceil(signal / 25)))
        for i in range(4):
            h = 8 + i * 6
            p.append(
                f'<rect x="{r - 52 + i * 13}" y="{98 - h}" width="8" height="{h}" fill="{accent}" '
                f'opacity="{0.9 if i < filled else 0.2}"/>'
            )
        p.append(f'<rect x="{bx}" y="{bb+10}" width="{round(bw*0.48)}" height="4" fill="{accent}" opacity="0.8"/>')
        p.append(f'<rect x="{round(bx + bw*0.5)}" y="{bb+10}" width="{round(bw*0.14)}" height="4" fill="{accent}" opacity="0.35"/>')
        p.append(f'<g font-family="{FONT}" font-size="12" font-weight="bold" letter-spacing="2">')
        p.append(f'<text x="{bx}" y="{bb+34}" fill="{holo_css}">{escape(o.footer)}</text>')
        p.append(f'<text x="{r}" y="{bb+34}" text-anchor="end" fill="{accent}">SIGNAL {signal}%</text>')
        p.append("</g>")

    p.append("</svg>")
    return "\n".join(p)


# ============================================================================
# Input loading (including GIF first-frame extraction) & external renderers
# ============================================================================

def extract_gif_first_frame(data):
    """If data is a multi-frame GIF, return a valid single-frame GIF of frame 0."""
    if len(data) < 14 or data[:6] not in (b"GIF87a", b"GIF89a"):
        return data
    try:
        pos = 6
        packed = data[10]
        pos += 7  # Logical Screen Descriptor
        if packed & 0x80:
            gct_size = 3 * (1 << ((packed & 0x07) + 1))
            pos += gct_size
        out = bytearray(data[:pos])
        frame_done = False

        while pos < len(data):
            b = data[pos]
            if b == 0x3B:  # Trailer
                break
            elif b == 0x21:  # Extension
                if pos + 2 > len(data):
                    return data
                label = data[pos + 1]
                ext_start = pos
                pos += 2
                while pos < len(data):
                    sz = data[pos]
                    pos += 1
                    if sz == 0:
                        break
                    pos += sz
                # Keep Graphic Control Extension for frame 0 (transparency) and skip NETSCAPE loop ext
                if label == 0xF9 and not frame_done:
                    out.extend(data[ext_start:pos])
            elif b == 0x2C:  # Image Descriptor
                img_start = pos
                if pos + 10 > len(data):
                    return data
                img_packed = data[pos + 9]
                pos += 10
                if img_packed & 0x80:
                    lct_size = 3 * (1 << ((img_packed & 0x07) + 1))
                    pos += lct_size
                pos += 1  # LZW minimum code size
                while pos < len(data):
                    sz = data[pos]
                    pos += 1
                    if sz == 0:
                        break
                    pos += sz
                out.extend(data[img_start:pos])
                frame_done = True
                break
            else:
                return data

        if not frame_done:
            return data
        out.append(0x3B)
        return bytes(out)
    except Exception:
        return data


def load_image_data_uri(path):
    """Read an image file (bounded to 50 MB) and encode it as a base64 data URI."""
    st = os.stat(path)
    if st.st_size > MAX_INPUT_BYTES:
        sys.exit(f"error: input image '{path}' exceeds maximum size ({MAX_INPUT_BYTES // (1024 * 1024)} MB)")
    ext = os.path.splitext(path)[1].lower()
    mime = SUPPORTED_EXTS.get(ext) or mimetypes.guess_type(path)[0] or "image/png"
    if mime not in SUPPORTED_EXTS.values():
        mime = "image/png"
    with open(path, "rb") as f:
        raw = f.read(MAX_INPUT_BYTES + 1)
    if len(raw) > MAX_INPUT_BYTES:
        sys.exit(f"error: input image '{path}' exceeds maximum size ({MAX_INPUT_BYTES // (1024 * 1024)} MB)")
    if mime == "image/gif":
        raw = extract_gif_first_frame(raw)
    b64 = base64.b64encode(raw).decode("ascii")
    return f"data:{mime};base64,{b64}", mime


def check_dependencies(formats):
    """Verify external tools required for the requested output formats."""
    missing_tools = []
    apt_pkgs = []
    brew_pkgs = []
    if ("png" in formats or "gif" in formats) and not shutil.which("rsvg-convert"):
        missing_tools.append("rsvg-convert")
        apt_pkgs.append("librsvg2-bin")
        brew_pkgs.append("librsvg")
    if "gif" in formats and not shutil.which("ffmpeg"):
        missing_tools.append("ffmpeg")
        apt_pkgs.append("ffmpeg")
        brew_pkgs.append("ffmpeg")
    if missing_tools:
        need_fmt = ", ".join(sorted(f for f in formats if f != "svg"))
        sys_name = platform.system()
        if sys_name == "Darwin":
            hint = f"Install on macOS with:\n  brew install {' '.join(brew_pkgs)}\n"
        elif sys_name == "Windows":
            hint = "Install on Windows via MSYS2/winget (librsvg + ffmpeg) and add them to PATH.\n"
        else:
            hint = f"Install on Linux Mint / Debian / Ubuntu with:\n  sudo apt install {' '.join(apt_pkgs)}\n"
        print(
            f"error: missing required tool(s) for {need_fmt} output: {', '.join(missing_tools)}\n"
            f"{hint}"
            f"(SVG output works without these tools: --formats svg)",
            file=sys.stderr,
        )
        sys.exit(1)


def rsvg(svg_text, out_png, width, tmpdir):
    path = os.path.join(tmpdir, "frame.svg")
    with open(path, "w", encoding="utf-8") as f:
        f.write(svg_text)
    subprocess.run(["rsvg-convert", "-w", str(width), path, "-o", out_png], check=True, timeout=60)


def render_one(img_path, out_base, o, formats):
    """Render all requested formats for a single input image."""
    out_dir = os.path.dirname(os.path.abspath(out_base))
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)

    href, mime = load_image_data_uri(img_path)

    if "svg" in formats:
        svg_path = out_base + ".svg"
        with open(svg_path, "w", encoding="utf-8") as f:
            f.write(build_svg(o, href, mime))
        print("wrote", svg_path)

    if "png" in formats or "gif" in formats:
        with tempfile.TemporaryDirectory() as tmp:
            if "png" in formats:
                png_path = out_base + ".png"
                rsvg(build_svg(o, href, mime, t=0.0, show_scan=False), png_path, o.size, tmp)
                print("wrote", png_path)

            if "gif" in formats:
                gif_path = out_base + ".gif"
                n = max(1, int(round(LOOP * o.fps)))
                for i in range(n):
                    t = i / o.fps
                    svg = build_svg(o, href, mime, t=t, noise_seed=o.seed + i // 10)
                    rsvg(svg, os.path.join(tmp, f"f{i:03d}.png"), o.gif_size, tmp)
                    print(f"\rrendering GIF frame {i+1}/{n}", end="", flush=True, file=sys.stderr)
                print("", file=sys.stderr)
                vf = (
                    "split[a][b];[a]palettegen=max_colors=64:stats_mode=diff[p];"
                    "[b][p]paletteuse=dither=bayer:bayer_scale=5:diff_mode=rectangle"
                )
                abs_gif = os.path.abspath(gif_path)
                subprocess.run(
                    [
                        "ffmpeg", "-y", "-loglevel", "error",
                        "-framerate", str(o.fps),
                        "-i", os.path.join(tmp, "f%03d.png"),
                        "-vf", vf,
                        "-loop", "0",
                        "-f", "gif",
                        f"file:{abs_gif}",
                    ],
                    check=True,
                    timeout=180,
                )
                print("wrote", gif_path)


# ============================================================================
# CLI parsing & presets
# ============================================================================

def _reject_json_constant(token):
    raise ValueError(f"non-standard JSON numeric constant not allowed: {token}")


def load_preset(path):
    """Load and validate a JSON preset file."""
    if not os.path.isfile(path):
        sys.exit(f"error: preset file not found: {path}")
    try:
        with open(path, "r", encoding="utf-8") as f:
            data = json.load(f, parse_constant=_reject_json_constant)
    except Exception as exc:
        sys.exit(f"error: failed to parse preset JSON '{path}': {exc}")
    if not isinstance(data, dict):
        sys.exit(f"error: preset '{path}' must be a JSON object")
    out = {}
    for k, v in data.items():
        if k in OPTION_TYPES and v is not None:
            try:
                out[k] = OPTION_TYPES[k](v)
            except (ValueError, TypeError) as exc:
                sys.exit(f"error: invalid value for '{k}' in preset '{path}': {exc}")
    return out


def build_parser():
    ap = argparse.ArgumentParser(
        description="Turn any image (or folder of images) into a Cyberpunk-style holocall portrait."
    )
    ap.add_argument("image", help="input image (PNG, JPG, GIF, WEBP, SVG) or folder for batch mode")
    ap.add_argument("-o", "--out", default=None, help="output path without extension (or output folder in batch mode)")
    ap.add_argument("--preset", default=None, help="path to JSON preset file (CLI flags override preset values)")
    ap.add_argument("--formats", default="svg,png,gif", help="comma list of svg,png,gif (default: svg,png,gif)")

    # Effect & layout options use SUPPRESS so we can merge: DEFAULTS < preset < explicit CLI flags
    ap.add_argument("--layout", choices=sorted(LAYOUTS), default=argparse.SUPPRESS,
                    help=f"call = framed incoming call, pfp = square profile picture (default: {DEFAULTS['layout']})")
    ap.add_argument("--name", default=argparse.SUPPRESS,
                    help=f"caller name shown under the header (default: {DEFAULTS['name']!r})")
    ap.add_argument("--header", default=argparse.SUPPRESS,
                    help=f"header text above caller name (default: {DEFAULTS['header']!r})")
    ap.add_argument("--footer", default=argparse.SUPPRESS,
                    help=f"footer label on bottom left (default: {DEFAULTS['footer']!r})")
    ap.add_argument("--signal", type=int, default=argparse.SUPPRESS,
                    help=f"signal percent, 0-100 (default: {DEFAULTS['signal']})")
    ap.add_argument("--color", default=argparse.SUPPRESS,
                    help=f"hologram color hex (default: {DEFAULTS['color']})")
    ap.add_argument("--accent", default=argparse.SUPPRESS,
                    help=f"frame and label color hex (default: {DEFAULTS['accent']})")
    ap.add_argument("--fit", choices=["cover", "contain"], default=argparse.SUPPRESS,
                    help=f"cover crops to fill, contain shows the whole image (default: {DEFAULTS['fit']})")
    ap.add_argument("--contrast", type=float, default=argparse.SUPPRESS,
                    help=f"image contrast multiplier (default: {DEFAULTS['contrast']})")
    ap.add_argument("--glow", type=float, default=argparse.SUPPRESS,
                    help=f"glow blur radius, 0 to disable (default: {DEFAULTS['glow']})")
    ap.add_argument("--chroma", type=float, default=argparse.SUPPRESS,
                    help=f"red/blue chromatic split distance in px (default: {DEFAULTS['chroma']})")
    ap.add_argument("--glitch", type=int, default=argparse.SUPPRESS,
                    help=f"max sideways jump of glitch bands in px (default: {DEFAULTS['glitch']})")
    ap.add_argument("--bands", type=int, default=argparse.SUPPRESS,
                    help=f"number of horizontal glitch bands (default: {DEFAULTS['bands']})")
    ap.add_argument("--noise", type=float, default=argparse.SUPPRESS,
                    help=f"static noise opacity, 0 to disable (default: {DEFAULTS['noise']})")
    ap.add_argument("--seed", type=int, default=argparse.SUPPRESS,
                    help=f"integer seed for deterministic glitch & flicker (default: {DEFAULTS['seed']})")
    ap.add_argument("--size", type=int, default=argparse.SUPPRESS,
                    help=f"PNG output width in px (default: {DEFAULTS['size']})")
    ap.add_argument("--gif-size", type=int, default=argparse.SUPPRESS,
                    help=f"GIF output width in px (default: {DEFAULTS['gif_size']})")
    ap.add_argument("--fps", type=int, default=argparse.SUPPRESS,
                    help=f"GIF frames per second (default: {DEFAULTS['fps']})")
    return ap


def resolve_options(args):
    """Merge DEFAULTS < preset JSON < explicit CLI flags and validate values."""
    cfg = dict(DEFAULTS)
    if args.preset:
        cfg.update(load_preset(args.preset))
    cli_vars = vars(args)
    for k in DEFAULTS:
        if k in cli_vars:
            cfg[k] = cli_vars[k]

    if cfg["layout"] not in LAYOUTS:
        sys.exit(f"error: invalid layout '{cfg['layout']}' (choose from {', '.join(LAYOUTS)})")
    if cfg["fit"] not in ("cover", "contain"):
        sys.exit(f"error: invalid fit '{cfg['fit']}' (choose 'cover' or 'contain')")
    try:
        cfg["color"] = normalize_hex(cfg["color"])
        cfg["accent"] = normalize_hex(cfg["accent"])
    except ValueError as exc:
        sys.exit(f"error: {exc}")
    for fk in ("contrast", "glow", "chroma", "noise"):
        if not math.isfinite(float(cfg[fk])):
            sys.exit(f"error: '{fk}' must be a finite number")
    if cfg["size"] <= 0 or cfg["gif_size"] <= 0 or cfg["fps"] <= 0:
        sys.exit("error: size, gif_size, and fps must be positive integers")

    # Enforce canonical bounds matching holo_studio & studio.html (Security M-7)
    cfg["signal"]   = max(0, min(100, int(cfg["signal"])))
    cfg["contrast"] = max(0.5, min(2.5, float(cfg["contrast"])))
    cfg["glow"]     = max(0.0, min(12.0, float(cfg["glow"])))
    cfg["chroma"]   = max(0.0, min(20.0, float(cfg["chroma"])))
    cfg["glitch"]   = max(0, min(200, int(cfg["glitch"])))
    cfg["bands"]    = max(0, min(10, int(cfg["bands"])))
    cfg["noise"]    = max(0.0, min(1.0, float(cfg["noise"])))
    cfg["size"]     = max(64, min(4096, int(cfg["size"])))
    cfg["gif_size"] = max(64, min(1024, int(cfg["gif_size"])))
    cfg["fps"]      = max(1, min(30, int(cfg["fps"])))

    return SimpleNamespace(**cfg)


def main(argv=None):
    ap = build_parser()
    args = ap.parse_args(argv)
    o = resolve_options(args)

    formats = {x.strip().lower() for x in args.formats.split(",") if x.strip()}
    unknown_fmt = formats - {"svg", "png", "gif"}
    if not formats or unknown_fmt:
        sys.exit(f"error: invalid format(s): {', '.join(sorted(unknown_fmt)) or '(empty)'} (use svg,png,gif)")

    if not os.path.exists(args.image):
        sys.exit(f"error: no such file or folder: {args.image}")

    check_dependencies(formats)

    if os.path.isdir(args.image):
        # Batch mode: collect regular (non-symlink) supported images before writing outputs
        entries = sorted(
            os.path.join(args.image, name)
            for name in os.listdir(args.image)
            if not os.path.islink(os.path.join(args.image, name))
            and os.path.isfile(os.path.join(args.image, name))
            and os.path.splitext(name)[1].lower() in SUPPORTED_EXTS
        )
        if not entries:
            sys.exit(f"error: no supported images found in folder: {args.image}")
        out_dir = args.out if args.out else args.image
        os.makedirs(out_dir, exist_ok=True)
        for img_path in entries:
            stem = os.path.splitext(os.path.basename(img_path))[0]
            base = os.path.join(out_dir, f"{stem}_holocall")
            render_one(img_path, base, o, formats)
    else:
        base = args.out if args.out else os.path.splitext(args.image)[0] + "_holocall"
        render_one(args.image, base, o, formats)


if __name__ == "__main__":
    main()
