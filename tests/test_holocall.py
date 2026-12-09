#!/usr/bin/env python3
"""Automated test suite for Holocall Studio.

Run with one command (Python 3.8+ standard library only):
  python3 tests/test_holocall.py
"""
import base64
import json
import math
import os
import struct
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CLI = os.path.join(ROOT, "holocall.py")
PRESETS_DIR = os.path.join(ROOT, "presets")

EXPECTED_PRESET_KEYS = {
    "layout", "name", "header", "footer", "signal", "color", "accent", "fit",
    "contrast", "glow", "chroma", "glitch", "bands", "noise", "seed",
    "size", "gif_size", "fps",
}


# ============================================================================
# Pure-stdlib synthetic portrait PNG & SVG generators + binary validators
# ============================================================================

def _png_chunk(tag, payload):
    crc = zlib.crc32(tag + payload) & 0xFFFFFFFF
    return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc)


def generate_test_portrait_png(path, width=320, height=384):
    """Generate a shaded Cyberpunk silhouette portrait PNG with transparent edges (stdlib only)."""
    rows = []
    cx, cy = width * 0.5, height * 0.42
    for y in range(height):
        row = bytearray(width * 4)
        for x in range(width):
            dx = (x - cx) / (width * 0.5)
            dy = (y - cy) / (height * 0.5)
            r = g = b = a = 0

            # Shoulders / jacket
            sx = (x - cx) / (width * 0.44)
            sy = (y - height * 0.96) / (height * 0.34)
            if sy <= 0.15 and (sx * sx + sy * sy * 0.85) <= 1.0:
                shade = max(0.0, 1.0 - 0.55 * math.hypot(sx + 0.15, sy + 0.3))
                v = int(65 + 145 * shade)
                # Collar highlight
                if abs(x - cx) < width * 0.16 and y > height * 0.66 and y < height * 0.84:
                    if abs(abs(x - cx) - (y - height * 0.65) * 0.7) < 8:
                        v = 235
                r, g, b, a = v, v, v, 255

            # Neck
            if abs(x - cx) < width * 0.085 and height * 0.54 < y < height * 0.72:
                v = int(130 - abs(x - cx) * 1.4)
                r, g, b, a = v, v, v, 255

            # Head oval with directional lighting
            hx = (x - cx) / (width * 0.22)
            hy = (y - height * 0.38) / (height * 0.22)
            hd = hx * hx + hy * hy
            if hd <= 1.0:
                light = max(0.0, 1.0 - 0.65 * math.hypot(hx + 0.25, hy + 0.25))
                v = int(75 + 170 * light)
                # Hair / helmet crown
                if hy < -0.35 + 0.25 * hx * hx:
                    v = int(min(255, v * 0.75 + 55))
                # Cyber-visor band across eyes
                if -0.18 < hy < 0.02 and abs(hx) < 0.86:
                    v = 250 if (-0.11 < hy < -0.04 and abs(hx) < 0.72) else 35
                # Cheek cyberware lines
                if 0.18 < hy < 0.62 and abs(abs(hx) - 0.45) < 0.045:
                    v = 245
                # Mouth contour
                if 0.46 < hy < 0.54 and abs(hx) < 0.34:
                    v = 55
                r, g, b, a = v, v, v, 255

            off = x * 4
            row[off] = r
            row[off + 1] = g
            row[off + 2] = b
            row[off + 3] = a
        rows.append(b"\x00" + bytes(row))

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    idat = zlib.compress(b"".join(rows), 6)
    png = b"\x89PNG\r\n\x1a\n" + _png_chunk(b"IHDR", ihdr) + _png_chunk(b"IDAT", idat) + _png_chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def generate_test_portrait_svg(path):
    """Generate a simple vector portrait SVG for testing SVG input."""
    svg = (
        '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 300 360" width="300" height="360">'
        '<path d="M40,360 C50,260 95,235 150,235 C205,235 250,260 260,360 Z" fill="#9c9c9c"/>'
        '<ellipse cx="150" cy="145" rx="62" ry="78" fill="#d8d8d8"/>'
        '<rect x="100" y="128" width="100" height="22" rx="8" fill="#222"/>'
        '<rect x="108" y="135" width="84" height="8" rx="4" fill="#fff"/>'
        '</svg>'
    )
    with open(path, "w", encoding="utf-8") as f:
        f.write(svg)


def read_png_dimensions(path):
    with open(path, "rb") as f:
        hdr = f.read(24)
    assert hdr[:8] == b"\x89PNG\r\n\x1a\n", f"not a PNG: {path}"
    assert hdr[12:16] == b"IHDR", f"missing IHDR: {path}"
    return struct.unpack(">II", hdr[16:24])


def count_gif_frames(path):
    """Parse a GIF87a/89a file and return (width, height, frame_count)."""
    with open(path, "rb") as f:
        data = f.read()
    assert data[:6] in (b"GIF87a", b"GIF89a"), f"not a GIF: {path}"
    w, h = struct.unpack("<HH", data[6:10])
    pos = 13
    if data[10] & 0x80:
        pos += 3 * (1 << ((data[10] & 0x07) + 1))
    frames = 0
    while pos < len(data):
        b = data[pos]
        if b == 0x3B:
            break
        elif b == 0x21:
            pos += 2
            while pos < len(data):
                sz = data[pos]
                pos += 1
                if sz == 0:
                    break
                pos += sz
        elif b == 0x2C:
            frames += 1
            packed = data[pos + 9]
            pos += 10
            if packed & 0x80:
                pos += 3 * (1 << ((packed & 0x07) + 1))
            pos += 1  # LZW min code size
            while pos < len(data):
                sz = data[pos]
                pos += 1
                if sz == 0:
                    break
                pos += sz
        else:
            raise AssertionError(f"unexpected GIF byte 0x{b:02x} at offset {pos}")
    return w, h, frames


def run_cli(args, env=None, expect_ok=True):
    cmd = [sys.executable, CLI] + args
    res = subprocess.run(cmd, capture_output=True, text=True, env=env)
    if expect_ok and res.returncode != 0:
        raise AssertionError(f"CLI failed ({res.returncode}): {' '.join(cmd)}\nSTDERR:\n{res.stderr}")
    return res


# ============================================================================
# Tests
# ============================================================================

def test_presets_schema():
    files = sorted(f for f in os.listdir(PRESETS_DIR) if f.endswith(".json"))
    assert len(files) >= 3, "expected shared presets in presets/"
    for fname in files:
        with open(os.path.join(PRESETS_DIR, fname), "r", encoding="utf-8") as f:
            data = json.load(f)
        missing = EXPECTED_PRESET_KEYS - set(data.keys())
        assert not missing, f"preset {fname} missing keys: {missing}"
    print(f"[PASS] preset schema validated ({len(files)} presets)")


def test_layouts_and_formats(tmp, portrait_png):
    # 1. call layout, all 3 formats (400px GIF)
    call_base = os.path.join(tmp, "out_call")
    run_cli([portrait_png, "--layout", "call", "--name", "V // TEST", "-o", call_base, "--formats", "svg,png,gif"])

    call_svg = call_base + ".svg"
    call_png = call_base + ".png"
    call_gif = call_base + ".gif"
    for p in (call_svg, call_png, call_gif):
        assert os.path.isfile(p) and os.path.getsize(p) > 0, f"missing/empty {p}"

    # Validate SVG XML
    with open(call_svg, "r", encoding="utf-8") as f:
        svg_text = f.read()
    root = ET.fromstring(svg_text)
    assert root.attrib.get("viewBox") == "0 0 600 720"
    assert "V // TEST" in svg_text
    assert "data:image/png;base64," in svg_text

    # Validate PNG dimensions (1024 wide, 600:720 aspect -> 1229 tall)
    pw, ph = read_png_dimensions(call_png)
    assert pw == 1024 and abs(ph - round(1024 * 720 / 600)) <= 1, f"bad call PNG dims: {pw}x{ph}"

    # Validate GIF frames & size (< 1MB at 400px)
    gw, gh, gframes = count_gif_frames(call_gif)
    gsize = os.path.getsize(call_gif)
    assert gw == 400 and gframes == 48, f"bad call GIF: {gw}x{gh}, {gframes} frames"
    assert gsize < 1_000_000, f"400px call GIF too large: {gsize} bytes (target < 1MB)"
    print(f"[PASS] call layout: PNG {pw}x{ph}, GIF {gw}x{gh} {gframes}f ({gsize // 1024} KB)")

    # 2. pfp layout, all 3 formats (512px GIF to also verify < 8MB target)
    pfp_base = os.path.join(tmp, "out_pfp")
    run_cli([
        portrait_png, "--layout", "pfp", "--gif-size", "512",
        "-o", pfp_base, "--formats", "svg,png,gif",
    ])
    pfp_svg = pfp_base + ".svg"
    pfp_png = pfp_base + ".png"
    pfp_gif = pfp_base + ".gif"

    with open(pfp_svg, "r", encoding="utf-8") as f:
        pfp_text = f.read()
    pfp_root = ET.fromstring(pfp_text)
    assert pfp_root.attrib.get("viewBox") == "0 0 600 600"
    assert "INCOMING CALL" not in pfp_text, "pfp layout should have no call frame text"

    ppw, pph = read_png_dimensions(pfp_png)
    assert ppw == 1024 and pph == 1024, f"bad pfp PNG dims: {ppw}x{pph}"

    pgw, pgh, pgframes = count_gif_frames(pfp_gif)
    pgsize = os.path.getsize(pfp_gif)
    assert pgw == 512 and pgh == 512 and pgframes == 48, f"bad pfp GIF: {pgw}x{pgh}, {pgframes} frames"
    assert pgsize < 8_000_000, f"512px pfp GIF too large: {pgsize} bytes (target < 8MB)"
    print(f"[PASS] pfp layout: PNG {ppw}x{pph}, GIF {pgw}x{pgh} {pgframes}f ({pgsize // 1024} KB)")

    return call_gif


def test_determinism(tmp, portrait_png):
    a = os.path.join(tmp, "det_a")
    b = os.path.join(tmp, "det_b")
    run_cli([portrait_png, "--seed", "1234", "-o", a, "--formats", "svg"])
    run_cli([portrait_png, "--seed", "1234", "-o", b, "--formats", "svg"])
    with open(a + ".svg", "rb") as fa, open(b + ".svg", "rb") as fb:
        assert fa.read() == fb.read(), "same seed produced non-identical SVG bytes"
    print("[PASS] determinism: same seed yields byte-identical SVG")


def test_preset_and_override(tmp, portrait_png):
    out = os.path.join(tmp, "preset_out")
    preset = os.path.join(PRESETS_DIR, "arasaka_alert.json")
    run_cli([portrait_png, "--preset", preset, "--name", "CUSTOM OVERRIDE", "-o", out, "--formats", "svg"])
    with open(out + ".svg", "r", encoding="utf-8") as f:
        txt = f.read()
    ET.fromstring(txt)
    assert "PRIORITY CALL" in txt, "preset header not applied"
    assert "CUSTOM OVERRIDE" in txt, "CLI flag did not override preset name"
    print("[PASS] preset loading and CLI override precedence")


def test_batch_mode(tmp, portrait_png):
    batch_in = os.path.join(tmp, "batch_in")
    batch_out = os.path.join(tmp, "batch_out")
    os.makedirs(batch_in, exist_ok=True)
    with open(portrait_png, "rb") as src, open(os.path.join(batch_in, "one.png"), "wb") as dst:
        dst.write(src.read())
    generate_test_portrait_svg(os.path.join(batch_in, "two.svg"))

    run_cli([batch_in, "-o", batch_out, "--formats", "svg"])
    for stem in ("one", "two"):
        p = os.path.join(batch_out, f"{stem}_holocall.svg")
        assert os.path.isfile(p), f"batch output missing: {p}"
        with open(p, "r", encoding="utf-8") as f:
            ET.fromstring(f.read())
    print("[PASS] batch mode on folder (PNG + SVG inputs)")


def test_gif_first_frame_input(tmp, multi_frame_gif):
    out = os.path.join(tmp, "from_gif")
    run_cli([multi_frame_gif, "-o", out, "--formats", "svg"])
    with open(out + ".svg", "r", encoding="utf-8") as f:
        svg = f.read()
    ET.fromstring(svg)
    marker = "data:image/gif;base64,"
    idx = svg.index(marker) + len(marker)
    end = svg.index('"', idx)
    raw = base64.b64decode(svg[idx:end])
    extracted_path = os.path.join(tmp, "extracted.gif")
    with open(extracted_path, "wb") as f:
        f.write(raw)
    _, _, frames = count_gif_frames(extracted_path)
    assert frames == 1, f"expected 1 extracted GIF frame, got {frames}"
    print("[PASS] multi-frame GIF input reduced cleanly to first frame")


def test_missing_tools_behavior(tmp, portrait_png):
    empty_env = dict(os.environ)
    empty_env["PATH"] = ""

    # SVG must still succeed without rsvg-convert or ffmpeg
    svg_out = os.path.join(tmp, "no_tools")
    run_cli([portrait_png, "-o", svg_out, "--formats", "svg"], env=empty_env, expect_ok=True)
    assert os.path.isfile(svg_out + ".svg")

    # PNG must fail cleanly with missing rsvg-convert message and OS-appropriate install hint
    res_png = run_cli([portrait_png, "-o", svg_out, "--formats", "png"], env=empty_env, expect_ok=False)
    assert res_png.returncode != 0
    assert "rsvg-convert" in res_png.stderr, res_png.stderr
    if sys.platform.startswith("linux"):
        assert "sudo apt install librsvg2-bin" in res_png.stderr, res_png.stderr
    elif sys.platform == "darwin":
        assert "brew install librsvg" in res_png.stderr, res_png.stderr
    else:
        assert "MSYS2/winget" in res_png.stderr, res_png.stderr

    # GIF must fail cleanly with missing rsvg-convert & ffmpeg message
    res_gif = run_cli([portrait_png, "-o", svg_out, "--formats", "gif"], env=empty_env, expect_ok=False)
    assert res_gif.returncode != 0
    assert "rsvg-convert" in res_gif.stderr and "ffmpeg" in res_gif.stderr, res_gif.stderr
    if sys.platform.startswith("linux"):
        assert "sudo apt install librsvg2-bin ffmpeg" in res_gif.stderr, res_gif.stderr
    print("[PASS] missing tools: SVG succeeds; PNG/GIF exit cleanly with OS-appropriate install hint")


def test_security_and_bounds(tmp, portrait_png):
    # 1. Reject NaN / Infinity inside JSON preset
    nan_preset = os.path.join(tmp, "nan_preset.json")
    with open(nan_preset, "w", encoding="utf-8") as f:
        f.write('{"contrast": NaN, "glow": Infinity}')
    res_nan = run_cli([portrait_png, "--preset", nan_preset, "--formats", "svg"], expect_ok=False)
    assert res_nan.returncode != 0, "expected NaN preset to fail"

    # 2. Reject invalid hex color with +/- signs (L-1)
    res_hex = run_cli([portrait_png, "--color", "-f-f-f", "--formats", "svg"], expect_ok=False)
    assert res_hex.returncode != 0, "expected signed hex color to fail"

    # 3. Clamp extreme bands/glow/fps gracefully (M-7)
    out = os.path.join(tmp, "clamped_out")
    run_cli([portrait_png, "--bands", "999", "--glow", "999", "--fps", "999", "-o", out, "--formats", "svg"])
    with open(out + ".svg", "r", encoding="utf-8") as f:
        svg = f.read()
    ET.fromstring(svg)
    assert svg.count('<clipPath id="band') == 10, "bands not clamped to 10"

    # 4. Symlinks inside batch directory are skipped (I-4)
    if hasattr(os, "symlink"):
        sym_in = os.path.join(tmp, "sym_batch")
        sym_out = os.path.join(tmp, "sym_out")
        os.makedirs(sym_in, exist_ok=True)
        with open(portrait_png, "rb") as src, open(os.path.join(sym_in, "real.png"), "wb") as dst:
            dst.write(src.read())
        try:
            os.symlink(portrait_png, os.path.join(sym_in, "linked.png"))
            run_cli([sym_in, "-o", sym_out, "--formats", "svg"])
            assert os.path.isfile(os.path.join(sym_out, "real_holocall.svg"))
            assert not os.path.exists(os.path.join(sym_out, "linked_holocall.svg")), "symlink should be skipped"
        except OSError:
            pass

    # 5. Static security check on studio.html (H-5)
    with open(os.path.join(ROOT, "studio.html"), "r", encoding="utf-8") as f:
        html = f.read()
    assert 'http-equiv="Content-Security-Policy"' in html
    assert "previewHost.innerHTML =" not in html
    assert "ALLOWED_MIMES" in html
    print("[PASS] security & bounds: NaN rejection, strict hex, clamping, symlink skip & studio.html CSP/XSS")


def main():
    svg_only = "--svg-only" in sys.argv
    with tempfile.TemporaryDirectory(prefix="holocall_test_") as tmp:
        portrait_png = os.path.join(tmp, "portrait.png")
        generate_test_portrait_png(portrait_png)

        test_presets_schema()
        if not svg_only:
            multi_frame_gif = test_layouts_and_formats(tmp, portrait_png)
        test_determinism(tmp, portrait_png)
        test_preset_and_override(tmp, portrait_png)
        test_batch_mode(tmp, portrait_png)
        if not svg_only:
            test_gif_first_frame_input(tmp, multi_frame_gif)
        test_missing_tools_behavior(tmp, portrait_png)
        test_security_and_bounds(tmp, portrait_png)

    print("\nAll Holocall Studio tests passed!")


if __name__ == "__main__":
    main()
