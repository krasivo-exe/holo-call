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
        empty_user_packs = os.path.join(tmp, "user_packs")
        os.makedirs(empty_user_packs, exist_ok=True)
        t0 = time.monotonic()
        res = subprocess.run(
            [BIN, "--user-packs-dir", empty_user_packs, "--self-test", tmp],
            capture_output=True, text=True,
        )
        elapsed_ms = (time.monotonic() - t0) * 1000.0
        assert res.returncode == 0, f"--self-test failed:\nSTDOUT: {res.stdout}\nSTDERR: {res.stderr}"
        assert "SELF-TEST OK" in res.stdout, res.stdout
        assert "9 packs, 169 symbols" in res.stdout, res.stdout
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
        empty_user_packs2 = os.path.join(tmp2, "user_packs")
        os.makedirs(empty_user_packs2, exist_ok=True)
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
        res2 = subprocess.run(
            [BIN, "--user-packs-dir", empty_user_packs2, "--self-test", tmp2],
            capture_output=True, text=True, env=env,
        )
        assert res2.returncode == 0, f"fallback --self-test failed:\nSTDOUT: {res2.stdout}\nSTDERR: {res2.stderr}"
        gw2, gh2, gf2, gb2 = parse_gif_info(os.path.join(tmp2, "logo_holocall.gif"))
        assert (gw2, gh2, gf2) == (400, 480, 48), f"bad fallback GIF: {gw2}x{gh2} {gf2}f"
        print(f"[PASS] zero-ffmpeg built-in C GIF89a fallback: {gw2}x{gh2}, {gf2}f ({gb2 // 1024} KB)")


def test_builtin_icon_packs_schema():
    packs_dir = os.path.join(ROOT, "icon_packs")
    assert os.path.isdir(packs_dir), f"missing icon_packs directory: {packs_dir}"
    files = sorted(f for f in os.listdir(packs_dir) if f.endswith(".holopack.json"))
    assert len(files) == 9, f"expected 9 built-in icon packs, found {len(files)}: {files}"

    seen_pack_ids = set()
    seen_sym_ids = set()
    total_syms = 0
    for fname in files:
        with open(os.path.join(packs_dir, fname), "r", encoding="utf-8") as f:
            data = json.load(f)
        assert data.get("format") == "holocall_icon_pack_v1", f"bad format in {fname}"
        pid = data.get("id")
        assert pid and pid not in seen_pack_ids, f"duplicate/missing pack id in {fname}"
        seen_pack_ids.add(pid)
        syms = data.get("symbols")
        assert isinstance(syms, list) and len(syms) > 0, f"empty symbols in {fname}"
        for sym in syms:
            sid = sym.get("id")
            assert sid and sid != "text" and sid not in seen_sym_ids, f"bad/dup symbol id {sid} in {fname}"
            seen_sym_ids.add(sid)
            assert sym.get("fill_path") or sym.get("stroke_path"), f"symbol {sid} missing paths"
            total_syms += 1

    assert total_syms == 169, f"expected 169 total built-in icons, got {total_syms}"
    print(f"[PASS] built-in icon_packs schema validated ({len(files)} packs, {total_syms} unique symbols)")


def test_modular_pack_import_export_cli():
    assert os.path.isfile(BIN), f"missing compiled binary: {BIN}"
    bin_abs = os.path.abspath(BIN)

    with tempfile.TemporaryDirectory(prefix="holo_packs_cli_") as tmp:
        user_dir = os.path.join(tmp, "user_packs")
        os.makedirs(user_dir, exist_ok=True)

        # 1. List packs from an unrelated working directory to prove exe-relative discovery
        res = subprocess.run(
            [bin_abs, "--user-packs-dir", user_dir, "--list-packs"],
            cwd=tmp, capture_output=True, text=True,
        )
        assert res.returncode == 0, f"--list-packs failed: {res.stderr}"
        rows = [line.split("\t") for line in res.stdout.strip().splitlines() if line.strip()]
        assert len(rows) == 9, f"expected 9 built-in packs, got {len(rows)}: {rows}"
        assert [r[0] for r in rows] == [
            "common", "tech", "vapor", "cyber", "corps", "gangs", "numbers", "crests", "regal"
        ], f"unexpected pack order: {rows}"
        assert sum(int(r[2]) for r in rows) == 169

        # 2. Export a built-in pack and verify round-trip fidelity
        exp_path = os.path.join(tmp, "vapor_export.holopack.json")
        res_exp = subprocess.run(
            [bin_abs, "--user-packs-dir", user_dir, "--export-pack", "vapor", exp_path],
            cwd=tmp, capture_output=True, text=True,
        )
        assert res_exp.returncode == 0, f"--export-pack failed: {res_exp.stderr}"
        with open(exp_path, "r", encoding="utf-8") as f:
            exp_data = json.load(f)
        assert exp_data["format"] == "holocall_icon_pack_v1"
        assert exp_data["id"] == "vapor"
        assert len(exp_data["symbols"]) == 20
        assert any(s["id"] == "vapor_sun" for s in exp_data["symbols"])

        # 3. Create & import a custom modular icon pack
        custom_src = os.path.join(tmp, "custom_mecha.holopack.json")
        custom_pack = {
            "format": "holocall_icon_pack_v1",
            "id": "custom_mecha",
            "name": "Mecha",
            "description": "Custom modular test pack",
            "author": "Test Suite",
            "version": "1.2",
            "order": 150,
            "symbols": [
                {
                    "id": "mecha_chevron",
                    "name": "Mecha Chevron",
                    "fill_path": "M0,-85 L85,20 L50,55 L0,-5 L-50,55 L-85,20 Z",
                    "stroke_path": None,
                    "default_stroke": 6.0,
                    "default_outline": False,
                },
                {
                    "id": "mecha_visor",
                    "name": "Mecha Visor",
                    "fill_path": "M-80,-25 L80,-25 L60,25 L-60,25 Z",
                    "stroke_path": "M-90,0 L90,0",
                    "default_stroke": 5.0,
                    "default_outline": False,
                },
            ],
        }
        with open(custom_src, "w", encoding="utf-8") as f:
            json.dump(custom_pack, f, indent=2)

        res_imp = subprocess.run(
            [bin_abs, "--user-packs-dir", user_dir, "--import-pack", custom_src],
            cwd=tmp, capture_output=True, text=True,
        )
        assert res_imp.returncode == 0, f"--import-pack failed: {res_imp.stderr}"
        assert "IMPORTED PACK custom_mecha" in res_imp.stdout
        assert os.path.isfile(os.path.join(user_dir, "custom_mecha.holopack.json"))

        # Verify persisted custom pack auto-loads on subsequent run
        res_list2 = subprocess.run(
            [bin_abs, "--user-packs-dir", user_dir, "--list-packs"],
            cwd=tmp, capture_output=True, text=True,
        )
        rows2 = [line.split("\t") for line in res_list2.stdout.strip().splitlines() if line.strip()]
        assert len(rows2) == 10, f"expected 10 packs after import, got {rows2}"
        assert rows2[-1][0] == "custom_mecha" and rows2[-1][2] == "2" and rows2[-1][3] == "custom"

        # 4. Verify self-test renders all 171 symbols including the imported custom pack
        st_dir = os.path.join(tmp, "st_custom")
        os.makedirs(st_dir, exist_ok=True)
        res_st = subprocess.run(
            [bin_abs, "--user-packs-dir", user_dir, "--self-test", st_dir],
            cwd=tmp, capture_output=True, text=True,
        )
        assert res_st.returncode == 0, f"self-test with custom pack failed: {res_st.stderr}"
        assert "10 packs, 171 symbols" in res_st.stdout, res_st.stdout

        # 5. Re-import updated version of same pack id (replaces in-place, no duplicate)
        custom_pack["symbols"].append({
            "id": "mecha_core",
            "name": "Mecha Core",
            "fill_path": "M0,-70 L70,0 L0,70 L-70,0 Z",
            "stroke_path": None,
            "default_stroke": 6.0,
            "default_outline": False,
        })
        with open(custom_src, "w", encoding="utf-8") as f:
            json.dump(custom_pack, f, indent=2)
        res_imp2 = subprocess.run(
            [bin_abs, "--user-packs-dir", user_dir, "--import-pack", custom_src],
            cwd=tmp, capture_output=True, text=True,
        )
        assert res_imp2.returncode == 0
        res_list3 = subprocess.run(
            [bin_abs, "--user-packs-dir", user_dir, "--list-packs"],
            cwd=tmp, capture_output=True, text=True,
        )
        rows3 = [line.split("\t") for line in res_list3.stdout.strip().splitlines() if line.strip()]
        assert len(rows3) == 10 and rows3[-1][2] == "3", f"pack update failed: {rows3}"

        # 6. Built-in packs cannot be removed; custom packs can be removed cleanly
        res_rm_bi = subprocess.run(
            [bin_abs, "--user-packs-dir", user_dir, "--remove-pack", "common"],
            cwd=tmp, capture_output=True, text=True,
        )
        assert res_rm_bi.returncode != 0, "expected built-in pack removal to be rejected"

        res_rm = subprocess.run(
            [bin_abs, "--user-packs-dir", user_dir, "--remove-pack", "custom_mecha"],
            cwd=tmp, capture_output=True, text=True,
        )
        assert res_rm.returncode == 0, f"--remove-pack failed: {res_rm.stderr}"
        assert not os.path.exists(os.path.join(user_dir, "custom_mecha.holopack.json"))

        res_list4 = subprocess.run(
            [bin_abs, "--user-packs-dir", user_dir, "--list-packs"],
            cwd=tmp, capture_output=True, text=True,
        )
        rows4 = [line.split("\t") for line in res_list4.stdout.strip().splitlines() if line.strip()]
        assert len(rows4) == 9, f"expected 9 packs after removal, got {rows4}"

        # 7. Reject malformed / unsafe packs cleanly
        bad_cases = [
            ("wrong_format", {"format": "holocall_logo_project_v1", "id": "bad", "name": "Bad", "symbols": [{"id": "x", "name": "X", "fill_path": "M0,0 L1,1 Z"}]}),
            ("traversal_id", {"format": "holocall_icon_pack_v1", "id": "../escape", "name": "Bad", "symbols": [{"id": "x", "name": "X", "fill_path": "M0,0 L1,1 Z"}]}),
            ("reserved_text", {"format": "holocall_icon_pack_v1", "id": "bad2", "name": "Bad", "symbols": [{"id": "text", "name": "Text", "fill_path": "M0,0 L1,1 Z"}]}),
            ("empty_syms", {"format": "holocall_icon_pack_v1", "id": "bad3", "name": "Bad", "symbols": []}),
        ]
        for label, payload in bad_cases:
            bp = os.path.join(tmp, f"{label}.json")
            with open(bp, "w", encoding="utf-8") as f:
                json.dump(payload, f)
            res_bad = subprocess.run(
                [bin_abs, "--user-packs-dir", user_dir, "--import-pack", bp],
                cwd=tmp, capture_output=True, text=True,
            )
            assert res_bad.returncode != 0, f"expected invalid pack '{label}' to fail"

        print("[PASS] modular icon pack CLI: list, export, import, persist, update, remove, and validation verified")


if __name__ == "__main__":
    test_builtin_icon_packs_schema()
    test_self_test_and_exports()
    test_modular_pack_import_export_cli()
    print("\nAll Holocall Emblem Studio tests passed!")
