#include "holo_render.h"
#include "symbols.h"

#include <glib.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * OOM-safe, overflow-checked dynamic string buffer & Base64 / XML helpers
 * (Fixes Security H-3: StrBuf realloc failure & size_t wraparound)
 * ========================================================================== */

typedef struct {
    char  *data;
    size_t len;
    size_t cap;
    int    oom;
} StrBuf;

static void sb_init(StrBuf *sb) {
    sb->cap = 4096;
    sb->len = 0;
    sb->oom = 0;
    sb->data = (char *)malloc(sb->cap);
    if (!sb->data) {
        sb->cap = 0;
        sb->oom = 1;
    } else {
        sb->data[0] = '\0';
    }
}

static void sb_fail(StrBuf *sb) {
    free(sb->data);
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
    sb->oom = 1;
}

static int sb_reserve(StrBuf *sb, size_t extra) {
    if (sb->oom || !sb->data) return 0;
    if (extra > SIZE_MAX - sb->len - 1) {
        sb_fail(sb);
        return 0;
    }
    size_t needed = sb->len + extra + 1;
    if (needed <= sb->cap) return 1;
    size_t ncap = sb->cap;
    while (ncap < needed) {
        if (ncap > SIZE_MAX / 2) {
            ncap = needed;
            break;
        }
        ncap *= 2;
    }
    char *nd = (char *)realloc(sb->data, ncap);
    if (!nd) {
        sb_fail(sb);
        return 0;
    }
    sb->data = nd;
    sb->cap = ncap;
    return 1;
}

static void sb_puts(StrBuf *sb, const char *s) {
    if (!s || sb->oom) return;
    size_t n = strlen(s);
    if (!sb_reserve(sb, n)) return;
    memcpy(sb->data + sb->len, s, n + 1);
    sb->len += n;
}

static void sb_printf(StrBuf *sb, const char *fmt, ...) {
    if (sb->oom) return;
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int need = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (need > 0 && sb_reserve(sb, (size_t)need)) {
        vsnprintf(sb->data + sb->len, (size_t)need + 1, fmt, ap2);
        sb->len += (size_t)need;
    }
    va_end(ap2);
}

static void sb_append_xml_escaped(StrBuf *sb, const char *s) {
    if (!s || sb->oom) return;
    for (; *s && !sb->oom; s++) {
        switch (*s) {
            case '&':  sb_puts(sb, "&amp;"); break;
            case '<':  sb_puts(sb, "&lt;"); break;
            case '>':  sb_puts(sb, "&gt;"); break;
            case '"':  sb_puts(sb, "&quot;"); break;
            case '\'': sb_puts(sb, "&#x27;"); break;
            default: {
                char ch[2] = {*s, '\0'};
                sb_puts(sb, ch);
                break;
            }
        }
    }
}

static char *base64_encode(const uint8_t *in, size_t len) {
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (!in) return NULL;
    if (len > (SIZE_MAX / 4) * 3 - 4) return NULL;
    size_t out_len = 4 * ((len + 2) / 3);
    char *out = (char *)malloc(out_len + 1);
    if (!out) return NULL;
    size_t j = 0;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = ((uint32_t)in[i]) << 16;
        if (i + 1 < len) v |= ((uint32_t)in[i + 1]) << 8;
        if (i + 2 < len) v |= ((uint32_t)in[i + 2]);
        out[j++] = T[(v >> 18) & 63];
        out[j++] = T[(v >> 12) & 63];
        out[j++] = (i + 1 < len) ? T[(v >> 6) & 63] : '=';
        out[j++] = (i + 2 < len) ? T[v & 63] : '=';
    }
    out[j] = '\0';
    return out;
}

static void sanitize_color_attr(const char *hex, const char *fallback, char out[16]) {
    double r, g, b;
    if (hex && parse_hex_rgb(hex, &r, &g, &b)) {
        format_hex_rgb(r, g, b, out);
    } else {
        snprintf(out, 16, "%s", fallback);
    }
}

/* ============================================================================
 * SVG Exporters (Raw Vector Logo SVG & holocall.py-identical Animated SVG)
 * ========================================================================== */

char *project_build_raw_svg(const LogoProject *proj) {
    if (!proj) return NULL;
    StrBuf sb;
    sb_init(&sb);
    sb_printf(&sb,
              "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 %d %d\" width=\"%d\" height=\"%d\">\n",
              LOGO_CANVAS_SIZE, LOGO_CANVAS_SIZE, LOGO_CANVAS_SIZE, LOGO_CANVAS_SIZE);

    /* Security (H-1): validate bg_color strictly before emitting */
    if (proj->bg_color[0]) {
        double br, bg, bb;
        if (parse_hex_rgb(proj->bg_color, &br, &bg, &bb)) {
            char safe_bg[16];
            format_hex_rgb(br, bg, bb, safe_bg);
            sb_printf(&sb, "  <rect width=\"%d\" height=\"%d\" fill=\"%s\"/>\n",
                      LOGO_CANVAS_SIZE, LOGO_CANVAS_SIZE, safe_bg);
        }
    }

    for (int i = 0; i < proj->layer_count; i++) {
        const Layer *l = &proj->layers[i];
        if (!l->visible || l->opacity <= 0.001) continue;

        double sx = (l->sx < 1.0 ? 1.0 : l->sx) * (l->flip_h ? -1.0 : 1.0);
        double sy = (l->sy < 1.0 ? 1.0 : l->sy) * (l->flip_v ? -1.0 : 1.0);
        double avg_s = (fabs(sx) + fabs(sy)) * 0.5;
        double sw_norm = (l->stroke_width * 100.0) / (avg_s > 1.0 ? avg_s : 1.0);

        char safe_col[16], safe_scol[16];
        sanitize_color_attr(l->color, "#ffffff", safe_col);
        sanitize_color_attr(l->stroke_color, "#000000", safe_scol);

        if (strcmp(l->symbol_id, "text") == 0) {
            const char *txt = l->text[0] ? l->text : "CYBER";
            const char *fill_c = (l->style == STYLE_OUTLINE) ? "none" : safe_col;
            const char *strk_c = (l->style == STYLE_FILL) ? "none"
                               : (l->style == STYLE_OUTLINE) ? safe_col : safe_scol;
            sb_printf(&sb, "  <g transform=\"translate(%.2f,%.2f) rotate(%.2f) scale(%.4f,%.4f)\" opacity=\"%.3f\">\n",
                      l->x, l->y, l->angle, sx / 100.0, sy / 100.0, l->opacity);
            sb_printf(&sb,
                      "    <text x=\"0\" y=\"0\" text-anchor=\"middle\" dominant-baseline=\"central\" "
                      "font-family=\"'Rajdhani','Orbitron','Arial Narrow',sans-serif\" font-weight=\"bold\" "
                      "font-size=\"92\" fill=\"%s\" stroke=\"%s\" stroke-width=\"%.2f\">",
                      fill_c, strk_c, sw_norm);
            sb_append_xml_escaped(&sb, txt);
            sb_puts(&sb, "</text>\n  </g>\n");
        } else {
            const SymbolDef *sym = symbols_find(l->symbol_id);
            if (!sym) sym = symbols_get(0);
            /* Security (M-5): guard against NULL when zero icon packs are loaded */
            if (!sym) continue;

            sb_printf(&sb, "  <g transform=\"translate(%.2f,%.2f) rotate(%.2f) scale(%.4f,%.4f)\" opacity=\"%.3f\">\n",
                      l->x, l->y, l->angle, sx / 100.0, sy / 100.0, l->opacity);

            if (sym->fill_path && sym->fill_path[0]) {
                const char *fill_c = (l->style == STYLE_OUTLINE) ? "none" : safe_col;
                const char *strk_c = (l->style == STYLE_FILL) ? "none"
                                   : (l->style == STYLE_OUTLINE) ? safe_col : safe_scol;
                /* Security (H-1): defense-in-depth XML escaping of path attribute */
                sb_puts(&sb, "    <path d=\"");
                sb_append_xml_escaped(&sb, sym->fill_path);
                sb_printf(&sb,
                          "\" fill-rule=\"evenodd\" fill=\"%s\" stroke=\"%s\" "
                          "stroke-width=\"%.2f\" stroke-linecap=\"round\" stroke-linejoin=\"miter\"/>\n",
                          fill_c, strk_c, sw_norm);
            }
            if (sym->stroke_path && sym->stroke_path[0]) {
                double sw = sym->default_stroke > 0 ? sym->default_stroke : sw_norm;
                if (l->style == STYLE_OUTLINE) sw = fmax(2.5, sw_norm);
                const char *sc = (l->style == STYLE_BOTH && sym->fill_path && sym->fill_path[0])
                               ? safe_scol : safe_col;
                sb_puts(&sb, "    <path d=\"");
                sb_append_xml_escaped(&sb, sym->stroke_path);
                sb_printf(&sb,
                          "\" fill=\"none\" stroke=\"%s\" stroke-width=\"%.2f\" "
                          "stroke-linecap=\"round\" stroke-linejoin=\"miter\"/>\n",
                          sc, sw);
            }
            sb_puts(&sb, "  </g>\n");
        }
    }

    sb_puts(&sb, "</svg>\n");
    return sb.oom ? NULL : sb.data;
}

static void append_tint_filter_xml(StrBuf *sb, const char *fid,
                                   double r, double g, double b,
                                   double contrast, double glow) {
    static const double lw[3] = {0.2126, 0.7152, 0.0722};
    double gain = 1.3;
    double inter = (1.0 - contrast) / 2.0;

    sb_printf(sb,
              "<filter id=\"%s\" x=\"-5%%\" y=\"-5%%\" width=\"110%%\" height=\"110%%\" "
              "color-interpolation-filters=\"sRGB\">"
              "<feComponentTransfer in=\"SourceGraphic\" result=\"c\">"
              "<feFuncR type=\"linear\" slope=\"%g\" intercept=\"%.3f\"/>"
              "<feFuncG type=\"linear\" slope=\"%g\" intercept=\"%.3f\"/>"
              "<feFuncB type=\"linear\" slope=\"%g\" intercept=\"%.3f\"/>"
              "</feComponentTransfer>"
              "<feColorMatrix in=\"c\" type=\"matrix\" values=\""
              "%.4f %.4f %.4f 0 0  "
              "%.4f %.4f %.4f 0 0  "
              "%.4f %.4f %.4f 0 0  "
              "%.4f %.4f %.4f 0 0.06\" result=\"t\"/>"
              "<feComposite in=\"t\" in2=\"SourceAlpha\" operator=\"in\" result=\"m\"/>",
              fid, contrast, inter, contrast, inter, contrast, inter,
              r * lw[0] * gain, r * lw[1] * gain, r * lw[2] * gain,
              g * lw[0] * gain, g * lw[1] * gain, g * lw[2] * gain,
              b * lw[0] * gain, b * lw[1] * gain, b * lw[2] * gain,
              lw[0] * 1.6, lw[1] * 1.6, lw[2] * 1.6);
    if (glow > 0.0) {
        sb_printf(sb,
                  "<feGaussianBlur in=\"m\" stdDeviation=\"%g\" result=\"b\"/>"
                  "<feMerge><feMergeNode in=\"b\"/><feMergeNode in=\"m\"/></feMerge>",
                  glow);
    }
    sb_puts(sb, "</filter>\n");
}

char *project_build_holocall_svg(const LogoProject *proj) {
    if (!proj) return NULL;
    HoloConfig o_local = proj->holo;
    holo_config_clamp(&o_local);
    const HoloConfig *o = &o_local;

    int W, H, bx, by, bw, bh;
    holo_get_base_layout(o->layout, &W, &H, &bx, &by, &bw, &bh);

    int ix = bx, iy = by, iw = bw, ih = bh;
    if (o->layout == LAYOUT_PFP && o->fit == FIT_CONTAIN) {
        ix = 88; iy = 88; iw = 424; ih = 424;
    }

    HoloPlan plan;
    holo_make_plan(o, bx, by, bw, bh, &plan);

    double hr = 0.369, hg = 0.965, hb = 1.0;
    parse_hex_rgb(o->color, &hr, &hg, &hb);
    char holo_css[32];
    snprintf(holo_css, sizeof(holo_css), "rgb(%d,%d,%d)",
             (int)lround(hr * 255.0), (int)lround(hg * 255.0), (int)lround(hb * 255.0));

    char safe_accent[16];
    sanitize_color_attr(o->accent, "#ff5c5c", safe_accent);

    char *raw_svg = project_build_raw_svg(proj);
    if (!raw_svg) return NULL;
    char *b64 = base64_encode((const uint8_t *)raw_svg, strlen(raw_svg));
    free(raw_svg);
    if (!b64) return NULL;

    StrBuf sb;
    sb_init(&sb);

    sb_printf(&sb,
              "<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"http://www.w3.org/1999/xlink\" "
              "viewBox=\"0 0 %d %d\" width=\"%d\" height=\"%d\">\n<defs>\n",
              W, H, W, H);

    sb_printf(&sb,
              "<image id=\"src\" x=\"%d\" y=\"%d\" width=\"%d\" height=\"%d\" "
              "preserveAspectRatio=\"xMidYMid %s\" href=\"data:image/svg+xml;base64,%s\" "
              "xlink:href=\"data:image/svg+xml;base64,%s\"/>\n",
              ix, iy, iw, ih, o->fit == FIT_COVER ? "slice" : "meet", b64, b64);
    free(b64);

    append_tint_filter_xml(&sb, "tMain", hr, hg, hb, o->contrast, o->glow);
    append_tint_filter_xml(&sb, "tRed",  1.0, 0.15, 0.25, o->contrast, 0.0);
    append_tint_filter_xml(&sb, "tBlue", 0.2, 0.35, 1.0,  o->contrast, 0.0);

    sb_printf(&sb, "<clipPath id=\"box\"><rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"%d\"/></clipPath>\n",
              bx, by, bw, bh);
    for (int i = 0; i < plan.band_count; i++) {
        sb_printf(&sb, "<clipPath id=\"band%d\"><rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"%d\"/></clipPath>\n",
                  i, bx, plan.bands[i].y, bw, plan.bands[i].h);
    }

    sb_printf(&sb,
              "<pattern id=\"scan\" width=\"4\" height=\"4\" patternUnits=\"userSpaceOnUse\">"
              "<rect width=\"4\" height=\"1\" fill=\"%s\" opacity=\"0.07\"/>"
              "<rect y=\"2\" width=\"4\" height=\"2\" fill=\"#000\" opacity=\"0.32\"/></pattern>\n",
              holo_css);
    sb_printf(&sb,
              "<filter id=\"noise\" x=\"0\" y=\"0\" width=\"100%%\" height=\"100%%\">"
              "<feTurbulence type=\"fractalNoise\" baseFrequency=\"0.85\" numOctaves=\"1\" seed=\"%d\"/>"
              "<feColorMatrix type=\"matrix\" values=\"0 0 0 0 %.3f  0 0 0 0 %.3f  0 0 0 0 %.3f  1.2 0 0 0 -0.45\"/>"
              "</filter>\n",
              o->seed, hr, hg, hb);
    sb_puts(&sb,
            "<radialGradient id=\"vig\" cx=\"50%\" cy=\"50%\" r=\"70%\">"
            "<stop offset=\"55%\" stop-color=\"#000\" stop-opacity=\"0\"/>"
            "<stop offset=\"100%\" stop-color=\"#000\" stop-opacity=\"0.75\"/></radialGradient>\n"
            "<linearGradient id=\"bg\" x1=\"0\" y1=\"0\" x2=\"0\" y2=\"1\">"
            "<stop offset=\"0\" stop-color=\"#03141c\"/><stop offset=\"1\" stop-color=\"#010609\"/></linearGradient>\n");

    sb_puts(&sb, "<g id=\"holo\">\n");
    if (o->chroma > 0.0) {
        sb_printf(&sb, "<use href=\"#src\" xlink:href=\"#src\" filter=\"url(#tRed)\" opacity=\"0.5\" transform=\"translate(%g,0)\"/>\n", -o->chroma);
        sb_printf(&sb, "<use href=\"#src\" xlink:href=\"#src\" filter=\"url(#tBlue)\" opacity=\"0.5\" transform=\"translate(%g,0)\"/>\n", o->chroma);
    }
    sb_puts(&sb, "<use href=\"#src\" xlink:href=\"#src\" filter=\"url(#tMain)\"/>\n</g>\n</defs>\n");

    sb_printf(&sb, "<rect width=\"%d\" height=\"%d\" fill=\"#05080c\"/>\n", W, H);
    sb_puts(&sb, "<g clip-path=\"url(#box)\">\n");
    sb_printf(&sb, "<rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"%d\" fill=\"url(#bg)\"/>\n", bx, by, bw, bh);

    sb_puts(&sb, "<g>\n<animate attributeName=\"opacity\" values=\"");
    for (int i = 0; i < 10; i++) {
        sb_printf(&sb, "%s%g", i ? ";" : "", plan.flicker[i]);
    }
    sb_printf(&sb, "\" dur=\"%gs\" calcMode=\"discrete\" repeatCount=\"indefinite\"/>\n", plan.flicker_dur);
    sb_puts(&sb, "<use href=\"#holo\" xlink:href=\"#holo\"/>\n");

    for (int i = 0; i < plan.band_count; i++) {
        const GlitchBand *b = &plan.bands[i];
        sb_printf(&sb, "<g clip-path=\"url(#band%d)\">\n", i);
        sb_printf(&sb, "<rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"%d\" fill=\"#02090d\"/>\n", bx, b->y, bw, b->h);
        sb_puts(&sb, "<use href=\"#holo\" xlink:href=\"#holo\"><animateTransform attributeName=\"transform\" type=\"translate\" values=\"");
        for (int j = 0; j < b->n_vals; j++) {
            sb_printf(&sb, "%s%d 0", j ? ";" : "", b->vals[j]);
        }
        sb_printf(&sb, "\" dur=\"%gs\" calcMode=\"discrete\" repeatCount=\"indefinite\"/></use>\n</g>\n", b->dur);
    }
    sb_puts(&sb, "</g>\n");

    sb_printf(&sb,
              "<rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"40\" fill=\"%s\" opacity=\"0.09\">"
              "<animate attributeName=\"y\" values=\"%d;%d\" dur=\"%gs\" repeatCount=\"indefinite\"/></rect>\n",
              bx, by - 40, bw, holo_css, by - 40, by + bh, HOLO_LOOP_SEC);

    sb_printf(&sb, "<rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"%d\" fill=\"url(#scan)\"/>\n", bx, by, bw, bh);
    if (o->noise > 0.0) {
        sb_printf(&sb, "<rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"%d\" filter=\"url(#noise)\" opacity=\"%g\"/>\n",
                  bx, by, bw, bh, o->noise);
    }
    sb_printf(&sb, "<rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"%d\" fill=\"url(#vig)\"/>\n</g>\n", bx, by, bw, bh);

    if (o->layout == LAYOUT_CALL) {
        int r = bx + bw, bb = by + bh;
        int sig = o->signal;
        int filled = (int)ceil((double)sig / 25.0);
        if (filled > 4) filled = 4;

        sb_printf(&sb, "<rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"%d\" fill=\"none\" stroke=\"%s\" stroke-opacity=\"0.35\"/>\n",
                  bx, by, bw, bh, holo_css);
        sb_printf(&sb, "<g stroke=\"%s\" stroke-width=\"3\" fill=\"none\">\n", safe_accent);
        sb_printf(&sb, "<path d=\"M%d,%d V%d H%d\"/><path d=\"M%d,%d H%d V%d\"/>\n",
                  bx, by + 20, by, bx + 20, r - 20, by, r, by + 20);
        sb_printf(&sb, "<path d=\"M%d,%d V%d H%d\"/><path d=\"M%d,%d H%d V%d\"/>\n</g>\n",
                  bx, bb - 20, bb, bx + 20, r - 20, bb, r, bb - 20);
        sb_puts(&sb, "<g font-family=\"'Rajdhani','Orbitron','Arial Narrow',sans-serif\" font-weight=\"bold\">\n");
        sb_printf(&sb, "<text x=\"%d\" y=\"62\" font-size=\"14\" letter-spacing=\"4\" fill=\"%s\">", bx, safe_accent);
        sb_append_xml_escaped(&sb, o->header);
        sb_puts(&sb, "</text>\n");
        sb_printf(&sb, "<text x=\"%d\" y=\"98\" font-size=\"30\" letter-spacing=\"3\" fill=\"%s\">", bx, holo_css);
        sb_append_xml_escaped(&sb, o->name);
        sb_puts(&sb, "</text>\n</g>\n");

        for (int i = 0; i < 4; i++) {
            int h = 8 + i * 6;
            sb_printf(&sb, "<rect x=\"%d\" y=\"%d\" width=\"8\" height=\"%d\" fill=\"%s\" opacity=\"%s\"/>\n",
                      r - 52 + i * 13, 98 - h, h, safe_accent, i < filled ? "0.9" : "0.2");
        }
        sb_printf(&sb, "<rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"4\" fill=\"%s\" opacity=\"0.8\"/>\n",
                  bx, bb + 10, (int)lround(bw * 0.48), safe_accent);
        sb_printf(&sb, "<rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"4\" fill=\"%s\" opacity=\"0.35\"/>\n",
                  (int)lround(bx + bw * 0.5), bb + 10, (int)lround(bw * 0.14), safe_accent);
        sb_puts(&sb, "<g font-family=\"'Rajdhani','Orbitron','Arial Narrow',sans-serif\" font-size=\"12\" font-weight=\"bold\" letter-spacing=\"2\">\n");
        sb_printf(&sb, "<text x=\"%d\" y=\"%d\" fill=\"%s\">", bx, bb + 34, holo_css);
        sb_append_xml_escaped(&sb, o->footer);
        sb_puts(&sb, "</text>\n");
        sb_printf(&sb, "<text x=\"%d\" y=\"%d\" text-anchor=\"end\" fill=\"%s\">SIGNAL %d%%</text>\n</g>\n",
                  r, bb + 34, safe_accent, sig);
    }

    sb_puts(&sb, "</svg>\n");
    return sb.oom ? NULL : sb.data;
}

static int write_text_file_atomic(const char *path, const char *txt, char *errbuf, size_t errsz) {
    if (!path || !txt) {
        if (errbuf) snprintf(errbuf, errsz, "Out of memory building SVG output");
        return 0;
    }
    GError *gerr = NULL;
    if (!g_file_set_contents(path, txt, -1, &gerr)) {
        if (errbuf) {
            snprintf(errbuf, errsz, "Cannot write file '%s': %s",
                     path, gerr ? gerr->message : "unknown error");
        }
        if (gerr) g_error_free(gerr);
        return 0;
    }
    return 1;
}

int export_raw_logo_svg(const LogoProject *proj, const char *path, char *errbuf, size_t errsz) {
    char *svg = project_build_raw_svg(proj);
    int ok = write_text_file_atomic(path, svg, errbuf, errsz);
    free(svg);
    return ok;
}

int export_holocall_svg(const LogoProject *proj, const char *path, char *errbuf, size_t errsz) {
    char *svg = project_build_holocall_svg(proj);
    int ok = write_text_file_atomic(path, svg, errbuf, errsz);
    free(svg);
    return ok;
}
