#!/usr/bin/env python3
"""Automated test suite for Holocall Emblem Studio (standalone C/GTK3 GUI)."""
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
import time
import xml.etree.ElementTree as ET

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.environ.get(
    "HOLO_STUDIO_BIN",
    os.path.join(ROOT, "holo_studio.exe" if os.name == "nt" else "holo_studio"),
)
CLI = os.path.join(ROOT, "holocall.py")


def read_png_dims(path):
    with open(path, "rb") as f:
        hdr = f.read(24)
    assert hdr[:8] == b"\x89PNG\r\n\x1a\n", f"not a PNG: {path}"
    assert hdr[12:16] == b"IHDR", f"missing IHDR: {path}"
    return struct.unpack(">II", hdr[16:24])


def parse_gif_info(path):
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
            pos += 1
            while pos < len(data):
                sz = data[pos]
                pos += 1
                if sz == 0:
                    break
                pos += sz
        else:
            raise AssertionError(f"unexpected GIF byte 0x{b:02x} at offset {pos}")
    return w, h, frames, len(data)


def test_self_test_and_exports():
    assert os.path.isfile(BIN), f"missing compiled binary: {BIN} (run `make`)"

    with tempfile.TemporaryDirectory(prefix="holo_studio_test_") as tmp:
        t0 = time.monotonic()
        res = subprocess.run([BIN, "--self-test", tmp], capture_output=True, text=True)
        elapsed_ms = (time.monotonic() - t0) * 1000.0
        assert res.returncode == 0, f"--self-test failed:\nSTDOUT: {res.stdout}\nSTDERR: {res.stderr}"
        assert "SELF-TEST OK" in res.stdout, res.stdout
        print(f"[PASS] {res.stdout.strip()} ({elapsed_ms:.0f} ms total)")

        # 1. Validate symbol sheet PNG (169 symbols -> 8x22 grid = 640x1760)
        sw, sh = read_png_dims(os.path.join(tmp, "symbol_sheet.png"))
        assert sw == 640 and sh == 1760, f"bad symbol sheet dims: {sw}x{sh}"

        # 2. Validate raw project JSON schema
        proj_path = os.path.join(tmp, "test_project.holologo.json")
        with open(proj_path, "r", encoding="utf-8") as f:
            proj = json.load(f)
        assert proj["format"] == "holocall_logo_project_v1"
        assert len(proj["layers"]) == 8
        assert "holo" in proj and proj["holo"]["layout"] == "pfp"
        print(f"[PASS] raw project JSON schema ({len(proj['layers'])} layers saved & reloaded)")

        # 3. Validate raw SVG & feed it directly into holocall.py for parity check
        raw_svg_path = os.path.join(tmp, "logo_raw.svg")
        holo_svg_path = os.path.join(tmp, "logo_holocall.svg")
        with open(raw_svg_path, "r", encoding="utf-8") as f:
            raw_svg = f.read()
        with open(holo_svg_path, "r", encoding="utf-8") as f:
            c_holo_svg = f.read()
        ET.fromstring(raw_svg)
        ET.fromstring(c_holo_svg)

        py_out = os.path.join(tmp, "py_from_raw")
        py_res = subprocess.run(
            [sys.executable, CLI, raw_svg_path, "--layout", "call", "--fit", "contain",
             "--name", "CYBER HORIZON", "--seed", "42", "--formats", "svg", "-o", py_out],
            capture_output=True, text=True
        )
        assert py_res.returncode == 0, f"holocall.py failed on raw logo SVG: {py_res.stderr}"
        with open(py_out + ".svg", "r", encoding="utf-8") as f:
            py_holo_svg = f.read()

        # Verify exact Mulberry32 parity (band clipPaths & flicker values match holocall.py bit-for-bit!)
        c_bands = re.findall(r'<clipPath id="band\d+"><rect [^>]+/></clipPath>', c_holo_svg)
        p_bands = re.findall(r'<clipPath id="band\d+"><rect [^>]+/></clipPath>', py_holo_svg)
        assert c_bands == p_bands and len(c_bands) == 3, f"band mismatch:\nC:  {c_bands}\nPY: {p_bands}"

        c_fl = re.search(r'<animate attributeName="opacity" values="([^"]+)"', c_holo_svg).group(1)
        p_fl = re.search(r'<animate attributeName="opacity" values="([^"]+)"', py_holo_svg).group(1)
        assert c_fl == p_fl, f"flicker mismatch:\nC:  {c_fl}\nPY: {p_fl}"
        print("[PASS] exact Mulberry32 SVG parity with holocall.py (bands & flicker identical)")

        # 4. Validate PNG outputs
        rw, rh = read_png_dims(os.path.join(tmp, "logo_raw.png"))
        hw, hh = read_png_dims(os.path.join(tmp, "logo_holocall.png"))
        assert (rw, rh) == (512, 512), f"bad raw PNG dims: {rw}x{rh}"
        assert (hw, hh) == (600, 720), f"bad holo PNG dims: {hw}x{hh}"
        print(f"[PASS] static PNG exports verified (raw {rw}x{rh}, holocall {hw}x{hh})")

        # 5. Validate GIF output (ffmpeg fast path)
        gw, gh, gframes, gbytes = parse_gif_info(os.path.join(tmp, "logo_holocall.gif"))
        assert (gw, gh, gframes) == (400, 480, 48), f"bad GIF: {gw}x{gh} {gframes}f"
        assert gbytes < 1_000_000, f"GIF too large: {gbytes} B"
        print(f"[PASS] animated GIF export (ffmpeg pipe): {gw}x{gh}, {gframes}f ({gbytes // 1024} KB)")

    # 6. Validate built-in zero-ffmpeg pure-C GIF89a fallback
    with tempfile.TemporaryDirectory(prefix="holo_studio_noffmpeg_") as tmp2:
        env = dict(os.environ)
        if os.name == "nt":
            # On Windows, portable bundles co-locate GTK3 DLLs beside the .exe so PATH=""
            # verifies both self-contained DLL bundling and zero-ffmpeg fallback.
            # For an unbundled build, drop only PATH entries containing ffmpeg.exe.
            bundled_dll = os.path.join(os.path.dirname(os.path.abspath(BIN)), "libgtk-3-0.dll")
            if os.path.isfile(bundled_dll):
                env["PATH"] = ""
            else:
                parts = [
                    p for p in env.get("PATH", "").split(os.pathsep)
                    if p and not os.path.isfile(os.path.join(p, "ffmpeg.exe"))
                ]
                env["PATH"] = os.pathsep.join(parts)
        else:
            env["PATH"] = ""
        res2 = subprocess.run([BIN, "--self-test", tmp2], capture_output=True, text=True, env=env)
        assert res2.returncode == 0, f"fallback --self-test failed:\nSTDOUT: {res2.stdout}\nSTDERR: {res2.stderr}"
        gw2, gh2, gf2, gb2 = parse_gif_info(os.path.join(tmp2, "logo_holocall.gif"))
        assert (gw2, gh2, gf2) == (400, 480, 48), f"bad fallback GIF: {gw2}x{gh2} {gf2}f"
        print(f"[PASS] zero-ffmpeg built-in C GIF89a fallback: {gw2}x{gh2}, {gf2}f ({gb2 // 1024} KB)")


if __name__ == "__main__":
    test_self_test_and_exports()
    print("\nAll Holocall Emblem Studio tests passed!")
