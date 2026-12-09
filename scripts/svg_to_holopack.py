#!/usr/bin/env python3
"""Convert a folder (or manifest) of SVG icons into a Holocall Studio .holopack.json pack.

Zero external dependencies (Python 3.8+ standard library only).
Handles:
  - <path>, <rect> (incl. rx/ry), <circle>, <ellipse>, <line>, <polyline>, <polygon>
  - Nested <g> and element SVG transform="" matrices (translate/scale/rotate/skewX/skewY/matrix)
  - All SVG path commands (M/m, L/l, H/h, V/v, C/c, S/s, Q/q, T/t, A/a, Z/z),
    canonicalizing everything into clean absolute M/L/C/Q/Z paths normalized to [-88, +88]
  - Automatic backdrop/helper path stripping (e.g. Game-icons black 512x512 rect, Tabler 24x24 box)
  - Provenance metadata (default_origin, per-symbol origin, license, source_url, author)
"""
import argparse
import json
import math
import os
import re
import sys
import xml.etree.ElementTree as ET


# ---- 2D Affine Matrix helpers: [a, b, c, d, e, f] represents:
#   x' = a*x + c*y + e
#   y' = b*x + d*y + f

IDENTITY = (1.0, 0.0, 0.0, 1.0, 0.0, 0.0)


def mat_mul(m1, m2):
    a1, b1, c1, d1, e1, f1 = m1
    a2, b2, c2, d2, e2, f2 = m2
    return (
        a1 * a2 + c1 * b2,
        b1 * a2 + d1 * b2,
        a1 * c2 + c1 * d2,
        b1 * c2 + d1 * d2,
        a1 * e2 + c1 * f2 + e1,
        b1 * e2 + d1 * f2 + f1,
    )


def mat_apply(m, x, y):
    a, b, c, d, e, f = m
    return (a * x + c * y + e, b * x + d * y + f)


def parse_transform(attr):
    if not attr:
        return IDENTITY
    m = IDENTITY
    for fn, args_str in re.findall(r"([a-zA-Z]+)\s*\(([^)]*)\)", attr):
        nums = [float(x) for x in re.findall(r"[-+]?(?:\d*\.\d+|\d+)(?:[eE][-+]?\d+)?", args_str)]
        fn = fn.lower()
        t = IDENTITY
        if fn == "matrix" and len(nums) >= 6:
            t = tuple(nums[:6])
        elif fn == "translate" and len(nums) >= 1:
            tx = nums[0]
            ty = nums[1] if len(nums) >= 2 else 0.0
            t = (1.0, 0.0, 0.0, 1.0, tx, ty)
        elif fn == "scale" and len(nums) >= 1:
            sx = nums[0]
            sy = nums[1] if len(nums) >= 2 else sx
            t = (sx, 0.0, 0.0, sy, 0.0, 0.0)
        elif fn == "rotate" and len(nums) >= 1:
            rad = math.radians(nums[0])
            ca, sa = math.cos(rad), math.sin(rad)
            if len(nums) >= 3:
                cx, cy = nums[1], nums[2]
                t = mat_mul((1, 0, 0, 1, cx, cy), mat_mul((ca, sa, -sa, ca, 0, 0), (1, 0, 0, 1, -cx, -cy)))
            else:
                t = (ca, sa, -sa, ca, 0.0, 0.0)
        elif fn == "skewx" and len(nums) >= 1:
            t = (1.0, 0.0, math.tan(math.radians(nums[0])), 1.0, 0.0, 0.0)
        elif fn == "skewy" and len(nums) >= 1:
            t = (1.0, math.tan(math.radians(nums[0])), 0.0, 1.0, 0.0, 0.0)
        m = mat_mul(m, t)
    return m


# ---- Elliptical Arc (W3C SVG 1.1 Appendix F.6) to Cubic Bezier segments ----

def arc_to_cubics(x1, y1, rx, ry, phi_deg, large_arc, sweep, x2, y2):
    if abs(x1 - x2) < 1e-9 and abs(y1 - y2) < 1e-9:
        return []
    rx = abs(rx)
    ry = abs(ry)
    if rx < 1e-9 or ry < 1e-9:
        return [("L", x2, y2)]

    phi = math.radians(phi_deg % 360.0)
    cos_p, sin_p = math.cos(phi), math.sin(phi)

    dx2 = (x1 - x2) * 0.5
    dy2 = (y1 - y2) * 0.5
    x1p = cos_p * dx2 + sin_p * dy2
    y1p = -sin_p * dx2 + cos_p * dy2

    rx_sq = rx * rx
    ry_sq = ry * ry
    x1p_sq = x1p * x1p
    y1p_sq = y1p * y1p

    lam = x1p_sq / rx_sq + y1p_sq / ry_sq
    if lam > 1.0:
        s = math.sqrt(lam)
        rx *= s
        ry *= s
        rx_sq = rx * rx
        ry_sq = ry * ry

    num = max(0.0, rx_sq * ry_sq - rx_sq * y1p_sq - ry_sq * x1p_sq)
    den = rx_sq * y1p_sq + ry_sq * x1p_sq
    coef = math.sqrt(num / den) if den > 1e-12 else 0.0
    if bool(large_arc) == bool(sweep):
        coef = -coef

    cxp = coef * (rx * y1p / ry)
    cyp = coef * (-ry * x1p / rx)

    cx = cos_p * cxp - sin_p * cyp + (x1 + x2) * 0.5
    cy = sin_p * cxp + cos_p * cyp + (y1 + y2) * 0.5

    def vec_angle(ux, uy, vx, vy):
        dot = ux * vx + uy * vy
        mag = math.hypot(ux, uy) * math.hypot(vx, vy)
        if mag < 1e-12:
            return 0.0
        c = max(-1.0, min(1.0, dot / mag))
        ang = math.acos(c)
        if ux * vy - uy * vx < 0.0:
            ang = -ang
        return ang

    ux, uy = (x1p - cxp) / rx, (y1p - cyp) / ry
    vx, vy = (-x1p - cxp) / rx, (-y1p - cyp) / ry
    theta1 = vec_angle(1.0, 0.0, ux, uy)
    dtheta = vec_angle(ux, uy, vx, vy)
    if not sweep and dtheta > 0:
        dtheta -= 2.0 * math.pi
    elif sweep and dtheta < 0:
        dtheta += 2.0 * math.pi

    n_segs = max(1, int(math.ceil(abs(dtheta) / (math.pi * 0.5))))
    delta = dtheta / n_segs
    alpha = (4.0 / 3.0) * math.tan(delta * 0.25)

    out = []
    t = theta1
    for _ in range(n_segs):
        t2 = t + delta
        ct1, st1 = math.cos(t), math.sin(t)
        ct2, st2 = math.cos(t2), math.sin(t2)

        p1x, p1y = ct1 - alpha * st1, st1 + alpha * ct1
        p2x, p2y = ct2 + alpha * st2, st2 - alpha * ct2
        ex, ey = ct2, st2

        def map_pt(px, py):
            sx, sy = rx * px, ry * py
            return (cos_p * sx - sin_p * sy + cx, sin_p * sx + cos_p * sy + cy)

        c1x, c1y = map_pt(p1x, p1y)
        c2x, c2y = map_pt(p2x, p2y)
        ex2, ey2 = map_pt(ex, ey)
        out.append(("C", c1x, c1y, c2x, c2y, ex2, ey2))
        t = t2
    return out


# ---- SVG Path d Parser -> Canonical absolute M/L/C/Q/Z command tuples ----

NUM_RE = re.compile(r"\s*,?\s*([-+]?(?:\d*\.\d+|\d+)(?:[eE][-+]?\d+)?)")
FLAG_RE = re.compile(r"\s*,?\s*([01])")


def parse_svg_path_d(d):
    """Parse any SVG path string into absolute commands:
       ('M', x, y), ('L', x, y), ('C', x1, y1, x2, y2, x, y), ('Q', x1, y1, x, y), ('Z',)
    """
    cmds = []
    n = len(d)
    i = 0
    cx = cy = sx = sy = 0.0
    last_cmd = ""
    last_ctrl_x = last_ctrl_y = 0.0

    def skip_sep():
        nonlocal i
        while i < n and (d[i].isspace() or d[i] == ","):
            i += 1

    def read_num():
        nonlocal i
        m = NUM_RE.match(d, i)
        if not m:
            return None
        i = m.end()
        return float(m.group(1))

    def read_flag():
        nonlocal i
        m = FLAG_RE.match(d, i)
        if not m:
            return None
        i = m.end()
        return int(m.group(1))

    cmd = ""
    while True:
        skip_sep()
        if i >= n:
            break
        if d[i].isalpha():
            cmd = d[i]
            i += 1
        elif not cmd:
            break

        if cmd in ("M", "m"):
            x = read_num()
            y = read_num()
            if x is None or y is None:
                break
            if cmd == "m":
                x += cx
                y += cy
            cx, cy = x, y
            sx, sy = x, y
            cmds.append(("M", cx, cy))
            last_cmd = cmd
            cmd = "L" if cmd == "M" else "l"
        elif cmd in ("L", "l"):
            x = read_num()
            y = read_num()
            if x is None or y is None:
                break
            if cmd == "l":
                x += cx
                y += cy
            cx, cy = x, y
            cmds.append(("L", cx, cy))
            last_cmd = cmd
        elif cmd in ("H", "h"):
            x = read_num()
            if x is None:
                break
            cx = (cx + x) if cmd == "h" else x
            cmds.append(("L", cx, cy))
            last_cmd = cmd
        elif cmd in ("V", "v"):
            y = read_num()
            if y is None:
                break
            cy = (cy + y) if cmd == "v" else y
            cmds.append(("L", cx, cy))
            last_cmd = cmd
        elif cmd in ("C", "c"):
            vals = [read_num() for _ in range(6)]
            if any(v is None for v in vals):
                break
            x1, y1, x2, y2, x, y = vals
            if cmd == "c":
                x1 += cx; y1 += cy
                x2 += cx; y2 += cy
                x += cx; y += cy
            cmds.append(("C", x1, y1, x2, y2, x, y))
            last_ctrl_x, last_ctrl_y = x2, y2
            cx, cy = x, y
            last_cmd = cmd
        elif cmd in ("S", "s"):
            vals = [read_num() for _ in range(4)]
            if any(v is None for v in vals):
                break
            x2, y2, x, y = vals
            if cmd == "s":
                x2 += cx; y2 += cy
                x += cx; y += cy
            if last_cmd in ("C", "c", "S", "s"):
                x1 = 2.0 * cx - last_ctrl_x
                y1 = 2.0 * cy - last_ctrl_y
            else:
                x1, y1 = cx, cy
            cmds.append(("C", x1, y1, x2, y2, x, y))
            last_ctrl_x, last_ctrl_y = x2, y2
            cx, cy = x, y
            last_cmd = cmd
        elif cmd in ("Q", "q"):
            vals = [read_num() for _ in range(4)]
            if any(v is None for v in vals):
                break
            x1, y1, x, y = vals
            if cmd == "q":
                x1 += cx; y1 += cy
                x += cx; y += cy
            cmds.append(("Q", x1, y1, x, y))
            last_ctrl_x, last_ctrl_y = x1, y1
            cx, cy = x, y
            last_cmd = cmd
        elif cmd in ("T", "t"):
            x = read_num()
            y = read_num()
            if x is None or y is None:
                break
            if cmd == "t":
                x += cx; y += cy
            if last_cmd in ("Q", "q", "T", "t"):
                x1 = 2.0 * cx - last_ctrl_x
                y1 = 2.0 * cy - last_ctrl_y
            else:
                x1, y1 = cx, cy
            cmds.append(("Q", x1, y1, x, y))
            last_ctrl_x, last_ctrl_y = x1, y1
            cx, cy = x, y
            last_cmd = cmd
        elif cmd in ("A", "a"):
            rx = read_num()
            ry = read_num()
            rot = read_num()
            laf = read_flag()
            sf = read_flag()
            x = read_num()
            y = read_num()
            if None in (rx, ry, rot, laf, sf, x, y):
                break
            if cmd == "a":
                x += cx; y += cy
            for seg in arc_to_cubics(cx, cy, rx, ry, rot, laf, sf, x, y):
                cmds.append(seg)
            cx, cy = x, y
            last_cmd = cmd
        elif cmd in ("Z", "z"):
            cmds.append(("Z",))
            cx, cy = sx, sy
            last_cmd = cmd
            cmd = ""
        else:
            break
    return cmds


# ---- Shape primitives -> Canonical commands ----

KAPPA = 0.5522847498307936


def rect_to_cmds(x, y, w, h, rx=0.0, ry=0.0):
    if w <= 0 or h <= 0:
        return []
    rx = max(0.0, min(rx, w * 0.5))
    ry = max(0.0, min(ry, h * 0.5))
    if rx == 0.0 and ry == 0.0:
        return [
            ("M", x, y),
            ("L", x + w, y),
            ("L", x + w, y + h),
            ("L", x, y + h),
            ("Z",),
        ]
    kx, ky = rx * KAPPA, ry * KAPPA
    return [
        ("M", x + rx, y),
        ("L", x + w - rx, y),
        ("C", x + w - rx + kx, y, x + w, y + ry - ky, x + w, y + ry),
        ("L", x + w, y + h - ry),
        ("C", x + w, y + h - ry + ky, x + w - rx + kx, y + h, x + w - rx, y + h),
        ("L", x + rx, y + h),
        ("C", x + rx - kx, y + h, x, y + h - ry + ky, x, y + h - ry),
        ("L", x, y + ry),
        ("C", x, y + ry - ky, x + rx - kx, y, x + rx, y),
        ("Z",),
    ]


def ellipse_to_cmds(cx, cy, rx, ry):
    if rx <= 0 or ry <= 0:
        return []
    kx, ky = rx * KAPPA, ry * KAPPA
    return [
        ("M", cx + rx, cy),
        ("C", cx + rx, cy + ky, cx + kx, cy + ry, cx, cy + ry),
        ("C", cx - kx, cy + ry, cx - rx, cy + ky, cx - rx, cy),
        ("C", cx - rx, cy - ky, cx - kx, cy - ry, cx, cy - ry),
        ("C", cx + kx, cy - ry, cx + rx, cy - ky, cx + rx, cy),
        ("Z",),
    ]


def poly_to_cmds(points_str, close):
    nums = [float(x) for x in re.findall(r"[-+]?(?:\d*\.\d+|\d+)(?:[eE][-+]?\d+)?", points_str or "")]
    if len(nums) < 4:
        return []
    cmds = [("M", nums[0], nums[1])]
    for j in range(2, len(nums) - 1, 2):
        cmds.append(("L", nums[j], nums[j + 1]))
    if close:
        cmds.append(("Z",))
    return cmds


def transform_cmds(cmds, m):
    out = []
    for c in cmds:
        op = c[0]
        if op in ("M", "L"):
            x, y = mat_apply(m, c[1], c[2])
            out.append((op, x, y))
        elif op == "Q":
            x1, y1 = mat_apply(m, c[1], c[2])
            x, y = mat_apply(m, c[3], c[4])
            out.append(("Q", x1, y1, x, y))
        elif op == "C":
            x1, y1 = mat_apply(m, c[1], c[2])
            x2, y2 = mat_apply(m, c[3], c[4])
            x, y = mat_apply(m, c[5], c[6])
            out.append(("C", x1, y1, x2, y2, x, y))
        elif op == "Z":
            out.append(("Z",))
    return out


def cmds_bbox(cmds):
    xs = []
    ys = []
    for c in cmds:
        op = c[0]
        if op in ("M", "L"):
            xs.append(c[1]); ys.append(c[2])
        elif op == "Q":
            xs.extend((c[1], c[3])); ys.extend((c[2], c[4]))
        elif op == "C":
            xs.extend((c[1], c[3], c[5])); ys.extend((c[2], c[4], c[6]))
    if not xs:
        return None
    return (min(xs), min(ys), max(xs), max(ys))


def is_full_backdrop(cmds, vb):
    """Detect full-viewBox rectangular backdrops (e.g. Game-icons black 512x512 background)."""
    if not cmds or vb is None:
        return False
    # Only consider single-subpath axis-aligned rectangles of 4-5 vertices
    if sum(1 for c in cmds if c[0] == "M") != 1:
        return False
    if any(c[0] in ("C", "Q") for c in cmds):
        return False
    pts = [(c[1], c[2]) for c in cmds if c[0] in ("M", "L")]
    if len(pts) < 4 or len(pts) > 5:
        return False
    vx, vy, vw, vh = vb
    bb = cmds_bbox(cmds)
    if bb is None:
        return False
    minx, miny, maxx, maxy = bb
    tol = max(vw, vh) * 0.02
    if (abs(minx - vx) <= tol and abs(miny - vy) <= tol and
            abs((maxx - minx) - vw) <= tol * 2 and abs((maxy - miny) - vh) <= tol * 2):
        # Verify every vertex sits on one of the 4 corners
        corners = {(vx, vy), (vx + vw, vy), (vx + vw, vy + vh), (vx, vy + vh)}
        for px, py in pts:
            if not any(abs(px - cx) <= tol and abs(py - cy) <= tol for cx, cy in corners):
                return False
        return True
    return False


def format_num(v):
    if abs(v) < 0.005:
        v = 0.0
    s = f"{v:.2f}".rstrip("0").rstrip(".")
    return "0" if s in ("", "-0") else s


def cmds_to_str(cmds):
    parts = []
    for c in cmds:
        op = c[0]
        if op in ("M", "L"):
            parts.append(f"{op}{format_num(c[1])},{format_num(c[2])}")
        elif op == "Q":
            parts.append(f"Q{format_num(c[1])},{format_num(c[2])} {format_num(c[3])},{format_num(c[4])}")
        elif op == "C":
            parts.append(
                f"C{format_num(c[1])},{format_num(c[2])} "
                f"{format_num(c[3])},{format_num(c[4])} "
                f"{format_num(c[5])},{format_num(c[6])}"
            )
        elif op == "Z":
            parts.append("Z")
    return " ".join(parts)


def parse_style_dict(style_str):
    out = {}
    if not style_str:
        return out
    for part in style_str.split(";"):
        if ":" in part:
            k, v = part.split(":", 1)
            out[k.strip().lower()] = v.strip()
    return out


def parse_len(val, default=0.0):
    if val is None:
        return default
    m = re.match(r"\s*([-+]?(?:\d*\.\d+|\d+)(?:[eE][-+]?\d+)?)", str(val))
    return float(m.group(1)) if m else default


def strip_ns(tag):
    return tag.split("}", 1)[-1] if "}" in tag else tag


def parse_css_classes(root):
    """Extract simple .class-name { prop: val; } rules from inline <style> elements."""
    rules = {}
    for el in root.iter():
        if strip_ns(el.tag).lower() == "style" and el.text:
            for sel_block, body in re.findall(r"([^{]+)\{([^}]*)\}", el.text):
                props = parse_style_dict(body)
                for sel in sel_block.split(","):
                    sel = sel.strip()
                    if sel.startswith("."):
                        cls = sel[1:].strip()
                        rules.setdefault(cls, {}).update(props)
    return rules


def convert_svg_file(svg_path, fit_mode="bbox", target_half=88.0, force_mode="auto", strip_backdrop=True):
    tree = ET.parse(svg_path)
    root = tree.getroot()
    css_classes = parse_css_classes(root)

    vb = None
    vb_str = root.attrib.get("viewBox") or root.attrib.get("viewbox")
    if vb_str:
        nums = [float(x) for x in re.findall(r"[-+]?(?:\d*\.\d+|\d+)(?:[eE][-+]?\d+)?", vb_str)]
        if len(nums) == 4 and nums[2] > 0 and nums[3] > 0:
            vb = tuple(nums)
    if vb is None:
        w = parse_len(root.attrib.get("width"), 24.0)
        h = parse_len(root.attrib.get("height"), 24.0)
        vb = (0.0, 0.0, max(w, 1.0), max(h, 1.0))

    fill_cmds = []
    stroke_cmds = []
    stroke_widths = []

    def inherit_style(elem, parent_style):
        st = dict(parent_style)
        for cls in elem.attrib.get("class", "").split():
            if cls in css_classes:
                st.update(css_classes[cls])
        for k in ("fill", "stroke", "stroke-width", "opacity", "fill-opacity", "stroke-opacity", "display", "visibility"):
            if k in elem.attrib:
                st[k] = elem.attrib[k].strip()
        if "style" in elem.attrib:
            st.update(parse_style_dict(elem.attrib["style"]))
        return st

    root_style = inherit_style(root, {"fill": "#000000", "stroke": "none", "stroke-width": "1"})

    def walk(elem, cur_mat, cur_style):
        tag = strip_ns(elem.tag).lower()
        if tag in ("defs", "clippath", "mask", "title", "desc", "metadata", "style", "script"):
            return
        st = inherit_style(elem, cur_style)
        if st.get("display") == "none" or st.get("visibility") == "hidden":
            return
        if st.get("opacity") in ("0", "0.0"):
            return

        mat = mat_mul(cur_mat, parse_transform(elem.attrib.get("transform", "")))

        local_cmds = None
        if tag == "path":
            d = elem.attrib.get("d", "")
            if d.strip():
                local_cmds = parse_svg_path_d(d)
        elif tag == "rect":
            x = parse_len(elem.attrib.get("x"), 0.0)
            y = parse_len(elem.attrib.get("y"), 0.0)
            w = parse_len(elem.attrib.get("width"), 0.0)
            h = parse_len(elem.attrib.get("height"), 0.0)
            rx = parse_len(elem.attrib.get("rx"), 0.0)
            ry = parse_len(elem.attrib.get("ry"), rx)
            if rx == 0.0 and ry > 0.0:
                rx = ry
            local_cmds = rect_to_cmds(x, y, w, h, rx, ry)
        elif tag == "circle":
            cx = parse_len(elem.attrib.get("cx"), 0.0)
            cy = parse_len(elem.attrib.get("cy"), 0.0)
            r = parse_len(elem.attrib.get("r"), 0.0)
            local_cmds = ellipse_to_cmds(cx, cy, r, r)
        elif tag == "ellipse":
            cx = parse_len(elem.attrib.get("cx"), 0.0)
            cy = parse_len(elem.attrib.get("cy"), 0.0)
            rx = parse_len(elem.attrib.get("rx"), 0.0)
            ry = parse_len(elem.attrib.get("ry"), 0.0)
            local_cmds = ellipse_to_cmds(cx, cy, rx, ry)
        elif tag == "line":
            x1 = parse_len(elem.attrib.get("x1"), 0.0)
            y1 = parse_len(elem.attrib.get("y1"), 0.0)
            x2 = parse_len(elem.attrib.get("x2"), 0.0)
            y2 = parse_len(elem.attrib.get("y2"), 0.0)
            local_cmds = [("M", x1, y1), ("L", x2, y2)]
        elif tag == "polyline":
            local_cmds = poly_to_cmds(elem.attrib.get("points", ""), close=False)
        elif tag == "polygon":
            local_cmds = poly_to_cmds(elem.attrib.get("points", ""), close=True)

        if local_cmds:
            tcmds = transform_cmds(local_cmds, mat)
            fill_val = st.get("fill", "#000000").lower()
            stroke_val = st.get("stroke", "none").lower()
            has_fill = fill_val not in ("none", "transparent") and st.get("fill-opacity") not in ("0", "0.0")
            has_stroke = stroke_val not in ("none", "transparent", "") and st.get("stroke-opacity") not in ("0", "0.0")

            # Skip invisible helper paths & full-canvas backdrops
            if not has_fill and not has_stroke:
                return
            if strip_backdrop and is_full_backdrop(tcmds, vb):
                return

            if force_mode == "fill":
                fill_cmds.extend(tcmds)
            elif force_mode == "stroke":
                stroke_cmds.extend(tcmds)
                stroke_widths.append(parse_len(st.get("stroke-width"), 2.0))
            else:
                if has_fill:
                    fill_cmds.extend(tcmds)
                if has_stroke:
                    stroke_cmds.extend(tcmds)
                    stroke_widths.append(parse_len(st.get("stroke-width"), 2.0))
        else:
            for child in elem:
                walk(child, mat, st)

    for child in root:
        walk(child, IDENTITY, root_style)

    all_cmds = fill_cmds + stroke_cmds
    if not all_cmds:
        return None

    if fit_mode == "viewbox":
        minx, miny, maxx, maxy = vb[0], vb[1], vb[0] + vb[2], vb[1] + vb[3]
    else:
        bb = cmds_bbox(all_cmds)
        if bb is None:
            return None
        minx, miny, maxx, maxy = bb

    bw = maxx - minx
    bh = maxy - miny
    span = max(bw, bh, 1e-6)
    scale = (2.0 * target_half) / span
    cx = (minx + maxx) * 0.5
    cy = (miny + maxy) * 0.5
    norm_mat = (scale, 0.0, 0.0, scale, -cx * scale, -cy * scale)

    nf = transform_cmds(fill_cmds, norm_mat) if fill_cmds else []
    ns = transform_cmds(stroke_cmds, norm_mat) if stroke_cmds else []

    fill_str = cmds_to_str(nf) if nf else None
    stroke_str = cmds_to_str(ns) if ns else None

    if stroke_widths:
        avg_sw = sum(stroke_widths) / len(stroke_widths)
        def_stroke = round(max(3.0, min(22.0, avg_sw * scale)), 1)
    else:
        def_stroke = 6.0

    return {
        "fill_path": fill_str,
        "stroke_path": stroke_str,
        "default_stroke": def_stroke,
        "default_outline": bool(stroke_str and not fill_str),
    }


def sanitize_slug(s, max_len=63):
    s = re.sub(r"[^a-zA-Z0-9_-]+", "_", s.strip().lower()).strip("_")
    if not s or s == "text":
        s = "icon"
    return s[:max_len]


def humanize_name(stem):
    return " ".join(w.capitalize() for w in re.split(r"[-_\s]+", stem) if w)


def main():
    ap = argparse.ArgumentParser(description="Convert SVGs into a Holocall Studio .holopack.json icon pack.")
    ap.add_argument("input", help="Directory of .svg files or a JSON manifest listing {file, id, name}")
    ap.add_argument("-o", "--out", required=True, help="Output .holopack.json path")
    ap.add_argument("--id", required=True, help="Pack slug id (e.g. game_tactical)")
    ap.add_argument("--name", required=True, help="Pack tab display name")
    ap.add_argument("--description", default="", help="Pack description")
    ap.add_argument("--author", default="", help="Author / attribution string")
    ap.add_argument("--license", default="", help="SPDX or human-readable license (e.g. MIT, CC BY 3.0, CC0 1.0)")
    ap.add_argument("--source-url", default="", help="Upstream source URL")
    ap.add_argument("--origin", choices=["human", "ai", "unknown"], default="human",
                    help="Provenance origin for all symbols (default: human)")
    ap.add_argument("--version", default="1.0")
    ap.add_argument("--order", type=int, default=100)
    ap.add_argument("--id-prefix", default="", help="Prefix for generated symbol IDs (defaults to '<pack_id>_')")
    ap.add_argument("--fit", choices=["bbox", "viewbox"], default="bbox")
    ap.add_argument("--margin", type=float, default=88.0, help="Target half-extent inside [-100..100] (default: 88)")
    ap.add_argument("--mode", choices=["auto", "fill", "stroke"], default="auto")
    ap.add_argument("--keep-backdrop", action="store_true", help="Do not strip full-viewBox backdrop rectangles")
    args = ap.parse_args()

    pack_id = sanitize_slug(args.id)
    id_prefix = args.id_prefix if args.id_prefix else f"{pack_id}_"

    entries = []
    if os.path.isdir(args.input):
        for fname in sorted(os.listdir(args.input)):
            if fname.lower().endswith(".svg"):
                stem = os.path.splitext(fname)[0]
                entries.append({
                    "file": os.path.join(args.input, fname),
                    "id": sanitize_slug(id_prefix + stem),
                    "name": humanize_name(stem),
                })
    else:
        with open(args.input, "r", encoding="utf-8") as f:
            raw = json.load(f)
        base_dir = os.path.dirname(os.path.abspath(args.input))
        for item in raw:
            fpath = item["file"]
            if not os.path.isabs(fpath):
                fpath = os.path.join(base_dir, fpath)
            stem = os.path.splitext(os.path.basename(fpath))[0]
            entries.append({
                "file": fpath,
                "id": sanitize_slug(item.get("id") or (id_prefix + stem)),
                "name": item.get("name") or humanize_name(stem),
                "origin": item.get("origin") or args.origin,
            })

    seen_ids = set()
    symbols = []
    skipped = 0
    for ent in entries:
        res = convert_svg_file(
            ent["file"],
            fit_mode=args.fit,
            target_half=args.margin,
            force_mode=args.mode,
            strip_backdrop=not args.keep_backdrop,
        )
        if not res or (not res["fill_path"] and not res["stroke_path"]):
            skipped += 1
            continue
        sid = ent["id"]
        base_sid = sid
        n_dup = 2
        while sid in seen_ids or sid == "text":
            suffix = f"_{n_dup}"
            sid = base_sid[: 63 - len(suffix)] + suffix
            n_dup += 1
        seen_ids.add(sid)
        symbols.append({
            "id": sid,
            "name": ent["name"][:63],
            "fill_path": res["fill_path"],
            "stroke_path": res["stroke_path"],
            "default_stroke": res["default_stroke"],
            "default_outline": res["default_outline"],
            "origin": ent.get("origin", args.origin),
        })

    if not symbols:
        sys.stderr.write("error: no symbols converted\n")
        return 1

    pack = {
        "format": "holocall_icon_pack_v1",
        "id": pack_id,
        "name": args.name,
        "description": args.description,
        "author": args.author,
        "version": args.version,
        "order": args.order,
        "default_origin": args.origin,
        "license": args.license,
        "source_url": args.source_url,
        "symbols": symbols,
    }
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "w", encoding="utf-8") as f:
        json.dump(pack, f, indent=2, ensure_ascii=False)
        f.write("\n")

    print(f"Wrote {args.out}: {len(symbols)} symbols ({skipped} skipped), origin={args.origin}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
