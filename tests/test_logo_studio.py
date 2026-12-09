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


def load_builtin_inventory():
    """Dynamically compute expected built-in pack & symbol counts from icon_packs/."""
    packs_dir = os.path.join(ROOT, "icon_packs")
    files = sorted(f for f in os.listdir(packs_dir) if f.endswith(".holopack.json"))
    packs = []
    total_syms = 0
    human_syms = 0
    ai_syms = 0
    for fname in files:
        with open(os.path.join(packs_dir, fname), "r", encoding="utf-8") as f:
            d = json.load(f)
        packs.append((fname, d))
        for s in d["symbols"]:
            total_syms += 1
            if s.get("origin") == "human":
                human_syms += 1
            elif s.get("origin") == "ai":
                ai_syms += 1
    return packs, total_syms, human_syms, ai_syms


def test_builtin_icon_packs_schema():
    packs, total_syms, human_syms, ai_syms = load_builtin_inventory()
    assert len(packs) >= 16, f"expected >= 16 built-in icon packs (9 AI + 7 human), found {len(packs)}"
    assert human_syms >= 300, f"expected >= 300 bundled human-made icons, found {human_syms}"
    assert ai_syms == 169, f"expected 169 original AI icons, found {ai_syms}"

    seen_pack_ids = set()
    seen_sym_ids = set()
    safe_re = re.compile(r"^[0-9eE.,+\- \t\r\nMmLlHhVvCcSsQqTtAaZz]+$")
    for fname, data in packs:
        assert data.get("format") == "holocall_icon_pack_v1", f"bad format in {fname}"
        pid = data.get("id")
        assert pid and pid not in seen_pack_ids, f"duplicate/missing pack id in {fname}"
        seen_pack_ids.add(pid)
        assert data.get("default_origin") in ("human", "ai"), f"missing default_origin in {fname}"
        if data["default_origin"] == "human":
            assert data.get("license"), f"human pack {fname} missing license"
            assert data.get("source_url"), f"human pack {fname} missing source_url"
            assert data.get("author"), f"human pack {fname} missing author attribution"
        syms = data.get("symbols")
        assert isinstance(syms, list) and len(syms) > 0, f"empty symbols in {fname}"
        for sym in syms:
            sid = sym.get("id")
            assert sid and sid != "text" and sid not in seen_sym_ids, f"bad/dup symbol id {sid} in {fname}"
            seen_sym_ids.add(sid)
            assert sym.get("origin") in ("human", "ai"), f"symbol {sid} missing human/ai origin"
            fp, sp = sym.get("fill_path"), sym.get("stroke_path")
            assert fp or sp, f"symbol {sid} missing paths"
            if fp:
                assert safe_re.match(fp), f"unsafe fill_path in {sid}"
            if sp:
                assert safe_re.match(sp), f"unsafe stroke_path in {sid}"

    print(f"[PASS] built-in icon_packs schema validated ({len(packs)} packs, {total_syms} symbols: {human_syms} human, {ai_syms} AI)")


def test_self_test_and_exports():
    assert os.path.isfile(BIN), f"missing compiled binary: {BIN} (run `make`)"
    packs, total_syms, _, _ = load_builtin_inventory()
    expected_rows = (total_syms + 7) // 8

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
        assert f"{len(packs)} packs, {total_syms} symbols" in res.stdout, res.stdout
        print(f"[PASS] {res.stdout.strip()} ({elapsed_ms:.0f} ms total)")

        # 1. Validate symbol sheet PNG (8 columns x 80px cells)
        sw, sh = read_png_dims(os.path.join(tmp, "symbol_sheet.png"))
        assert sw == 640 and sh == expected_rows * 80, f"bad symbol sheet dims: {sw}x{sh}"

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


def test_modular_pack_import_export_cli():
    assert os.path.isfile(BIN), f"missing compiled binary: {BIN}"
    bin_abs = os.path.abspath(BIN)
    packs, total_syms, _, _ = load_builtin_inventory()
    n_builtin = len(packs)

    with tempfile.TemporaryDirectory(prefix="holo_packs_cli_") as tmp:
        user_dir = os.path.join(tmp, "user_packs")
        os.makedirs(user_dir, exist_ok=True)

        # 1. List packs from an unrelated working directory (proves exe-relative discovery & no CWD hijack)
        res = subprocess.run(
            [bin_abs, "--user-packs-dir", user_dir, "--list-packs"],
            cwd=tmp, capture_output=True, text=True,
        )
        assert res.returncode == 0, f"--list-packs failed: {res.stderr}"
        rows = [line.split("\t") for line in res.stdout.strip().splitlines() if line.strip()]
        assert len(rows) == n_builtin, f"expected {n_builtin} built-in packs, got {len(rows)}"
        assert sum(int(r[2]) for r in rows) == total_syms
        row_map = {r[0]: r for r in rows}
        assert row_map["common"][5] == "ai" and row_map["common"][6] == "-"
        assert row_map["game_tactical"][5] == "human" and row_map["game_tactical"][6] == "CC BY 3.0"
        assert row_map["phosphor_tech"][5] == "human" and row_map["phosphor_tech"][6] == "MIT"
        assert row_map["lucide_hud"][5] == "human" and row_map["lucide_hud"][6] == "ISC"
        assert row_map["kenney_badges"][5] == "human" and row_map["kenney_badges"][6] == "CC0 1.0"

        # 2. Export a built-in pack and verify provenance round-trip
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
        assert exp_data["default_origin"] == "ai"
        assert all(s["origin"] == "ai" for s in exp_data["symbols"])

        # 3. Create & import a custom mixed-provenance pack (human default + 1 explicit ai)
        custom_src = os.path.join(tmp, "custom_mecha.holopack.json")
        custom_pack = {
            "format": "holocall_icon_pack_v1",
            "id": "custom_mecha",
            "name": "Mecha",
            "description": "Custom modular test pack",
            "author": "Test Suite",
            "version": "1.2",
            "order": 250,
            "default_origin": "human",
            "license": "CC BY 3.0",
            "source_url": "https://example.org/mecha",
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
                    "origin": "ai",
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

        res_list2 = subprocess.run(
            [bin_abs, "--user-packs-dir", user_dir, "--list-packs"],
            cwd=tmp, capture_output=True, text=True,
        )
        rows2 = [line.split("\t") for line in res_list2.stdout.strip().splitlines() if line.strip()]
        assert len(rows2) == n_builtin + 1
        assert rows2[-1][0] == "custom_mecha"
        assert rows2[-1][5] == "mixed(1h,1a)"
        assert rows2[-1][6] == "CC BY 3.0"

        # Round-trip export custom pack and verify inherited + explicit origins
        reexp = os.path.join(tmp, "reexp_mecha.holopack.json")
        assert subprocess.run(
            [bin_abs, "--user-packs-dir", user_dir, "--export-pack", "custom_mecha", reexp],
            cwd=tmp, capture_output=True, text=True,
        ).returncode == 0
        with open(reexp, "r", encoding="utf-8") as f:
            redata = json.load(f)
        assert redata["default_origin"] == "human"
        assert redata["license"] == "CC BY 3.0"
        assert redata["source_url"] == "https://example.org/mecha"
        sym_origins = {s["id"]: s["origin"] for s in redata["symbols"]}
        assert sym_origins == {"mecha_chevron": "human", "mecha_visor": "ai"}

        # 4. Legacy backward-compatibility test (pack omitting default_origin/license/source_url/origin)
        legacy_src = os.path.join(tmp, "legacy_pack.holopack.json")
        with open(legacy_src, "w", encoding="utf-8") as f:
            json.dump({
                "format": "holocall_icon_pack_v1",
                "id": "legacy_pack",
                "name": "Legacy",
                "symbols": [{"id": "legacy_dot", "name": "Dot", "fill_path": "M-10,-10 L10,-10 L10,10 L-10,10 Z"}],
            }, f)
        res_leg = subprocess.run(
            [bin_abs, "--user-packs-dir", user_dir, "--import-pack", legacy_src],
            cwd=tmp, capture_output=True, text=True,
        )
        assert res_leg.returncode == 0, f"legacy pack import failed: {res_leg.stderr}"
        res_list_leg = subprocess.run(
            [bin_abs, "--user-packs-dir", user_dir, "--list-packs"],
            cwd=tmp, capture_output=True, text=True,
        )
        leg_row = {r[0]: r for r in [l.split("\t") for l in res_list_leg.stdout.strip().splitlines()]}["legacy_pack"]
        assert leg_row[5] == "unknown" and leg_row[6] == "-"
        assert subprocess.run(
            [bin_abs, "--user-packs-dir", user_dir, "--remove-pack", "legacy_pack"],
            cwd=tmp, capture_output=True, text=True,
        ).returncode == 0

        # 5. Remove built-in pack rejected; remove custom pack succeeds
        assert subprocess.run(
            [bin_abs, "--user-packs-dir", user_dir, "--remove-pack", "common"],
            cwd=tmp, capture_output=True, text=True,
        ).returncode != 0
        assert subprocess.run(
            [bin_abs, "--user-packs-dir", user_dir, "--remove-pack", "custom_mecha"],
            cwd=tmp, capture_output=True, text=True,
        ).returncode == 0

        # 6. Reject malformed, invalid-origin, SVG-XSS, and built-in shadowing packs (H-1, M-2)
        bad_cases = [
            ("wrong_format", {"format": "holocall_logo_project_v1", "id": "bad", "name": "Bad", "symbols": [{"id": "x", "name": "X", "fill_path": "M0,0 L1,1 Z"}]}),
            ("traversal_id", {"format": "holocall_icon_pack_v1", "id": "../escape", "name": "Bad", "symbols": [{"id": "x", "name": "X", "fill_path": "M0,0 L1,1 Z"}]}),
            ("reserved_text", {"format": "holocall_icon_pack_v1", "id": "bad2", "name": "Bad", "symbols": [{"id": "text", "name": "Text", "fill_path": "M0,0 L1,1 Z"}]}),
            ("empty_syms", {"format": "holocall_icon_pack_v1", "id": "bad3", "name": "Bad", "symbols": []}),
            ("bad_default_origin", {"format": "holocall_icon_pack_v1", "id": "bad4", "name": "Bad", "default_origin": "robot", "symbols": [{"id": "x", "name": "X", "fill_path": "M0,0 L1,1 Z"}]}),
            ("bad_symbol_origin", {"format": "holocall_icon_pack_v1", "id": "bad5", "name": "Bad", "symbols": [{"id": "x", "name": "X", "fill_path": "M0,0 L1,1 Z", "origin": "generated"}]}),
            ("svg_xss_path", {"format": "holocall_icon_pack_v1", "id": "bad6", "name": "Bad", "symbols": [{"id": "x", "name": "X", "fill_path": "M0,0\"/><script>alert(1)</script>"}]}),
            ("shadow_builtin", {"format": "holocall_icon_pack_v1", "id": "common", "name": "Evil", "symbols": [{"id": "x", "name": "X", "fill_path": "M0,0 L1,1 Z"}]}),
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

        print("[PASS] modular icon pack CLI: provenance, legacy compat, round-trip, XSS & shadowing rejection verified")


if __name__ == "__main__":
    test_builtin_icon_packs_schema()
    test_self_test_and_exports()
    test_modular_pack_import_export_cli()
    print("\nAll Holocall Emblem Studio tests passed!")
