#include "holo_render.h"
#include "symbols.h"

#include <gio/gio.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Dynamic string buffer & Base64 / XML helpers
 * ========================================================================== */

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} StrBuf;

static void sb_init(StrBuf *sb) {
    sb->cap = 4096;
    sb->len = 0;
    sb->data = (char *)malloc(sb->cap);
    if (sb->data) sb->data[0] = '\0';
}

static void sb_reserve(StrBuf *sb, size_t extra) {
    if (!sb->data) return;
    if (sb->len + extra + 1 <= sb->cap) return;
    size_t ncap = sb->cap * 2;
    while (ncap < sb->len + extra + 1) ncap *= 2;
    char *nd = (char *)realloc(sb->data, ncap);
    if (nd) { sb->data = nd; sb->cap = ncap; }
}

static void sb_puts(StrBuf *sb, const char *s) {
    if (!s || !sb->data) return;
    size_t n = strlen(s);
    sb_reserve(sb, n);
    memcpy(sb->data + sb->len, s, n + 1);
    sb->len += n;
}

static void sb_printf(StrBuf *sb, const char *fmt, ...) {
    if (!sb->data) return;
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int need = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (need > 0) {
        sb_reserve(sb, (size_t)need);
        vsnprintf(sb->data + sb->len, (size_t)need + 1, fmt, ap2);
        sb->len += (size_t)need;
    }
    va_end(ap2);
}

static void sb_append_xml_escaped(StrBuf *sb, const char *s) {
    for (; s && *s; s++) {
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

/* ============================================================================
 * Layout geometry (exact match to holocall.py)
 * ========================================================================== */

static void get_base_layout(HoloLayout layout, int *W, int *H, int *bx, int *by, int *bw, int *bh) {
    if (layout == LAYOUT_PFP) {
        *W = 600; *H = 600;
        *bx = 0; *by = 0; *bw = 600; *bh = 600;
    } else {
        *W = 600; *H = 720;
        *bx = 92; *by = 120; *bw = 416; *bh = 510;
    }
}

void holo_layout_dimensions(HoloLayout layout, int target_w, int *out_w, int *out_h) {
    int W, H, bx, by, bw, bh;
    get_base_layout(layout, &W, &H, &bx, &by, &bw, &bh);
    if (target_w < 64) target_w = 64;
    *out_w = target_w;
    *out_h = (int)lround((double)target_w * (double)H / (double)W);
}

/* ============================================================================
 * Fast Native C Hologram Filter Pipeline (matches holocall.py SVG filters)
 * ========================================================================== */

static inline uint8_t clamp_u8(int v) {
    return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

static inline float clamp01(float v) {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

/* Apply holocall.py's tint_filter (contrast -> Rec.709 luminance tint + alpha -> SourceAlpha mask)
   Source and dest are Cairo ARGB32 premultiplied buffers of size w x h. */
static void apply_tint_filter(const uint32_t *src, uint32_t *dst, int w, int h,
                              float tr, float tg, float tb, float contrast) {
    float inter = (1.0f - contrast) * 0.5f;
    int n = w * h;
    for (int i = 0; i < n; i++) {
        uint32_t px = src[i];
        uint32_t a8 = (px >> 24) & 0xFFu;
        if (a8 == 0) {
            dst[i] = 0;
            continue;
        }
        /* Un-premultiply sRGB channels */
        float inv_a = 1.0f / (float)a8;
        float r = ((px >> 16) & 0xFFu) * inv_a;
        float g = ((px >>  8) & 0xFFu) * inv_a;
        float b = (px & 0xFFu) * inv_a;

        /* Linear contrast transfer */
        r = clamp01(r * contrast + inter);
        g = clamp01(g * contrast + inter);
        b = clamp01(b * contrast + inter);

        /* Rec.709 luminance with 1.3 gain and alpha = (1.6 * lum + 0.06) * SourceAlpha */
        float lum = 0.2126f * r + 0.7152f * g + 0.0722f * b;
        float out_r = clamp01(tr * lum * 1.3f);
        float out_g = clamp01(tg * lum * 1.3f);
        float out_b = clamp01(tb * lum * 1.3f);
        float src_a = (float)a8 * (1.0f / 255.0f);
        float out_a = clamp01(lum * 1.6f + 0.06f) * src_a;

        /* Store premultiplied ARGB32 */
        uint32_t oa = (uint32_t)(out_a * 255.0f + 0.5f);
        uint32_t or_ = (uint32_t)(out_r * out_a * 255.0f + 0.5f);
        uint32_t og = (uint32_t)(out_g * out_a * 255.0f + 0.5f);
        uint32_t ob = (uint32_t)(out_b * out_a * 255.0f + 0.5f);
        dst[i] = (oa << 24) | (or_ << 16) | (og << 8) | ob;
    }
}

/* 3-pass separable box blur approximating Gaussian blur (W3C SVG feGaussianBlur spec) */
static void box_blur_h(const uint32_t *src, uint32_t *dst, int w, int h, int rad) {
    int diam = rad * 2 + 1;
    float inv = 1.0f / (float)diam;
    for (int y = 0; y < h; y++) {
        const uint32_t *row = src + y * w;
        uint32_t *out = dst + y * w;
        int sa = 0, sr = 0, sg = 0, sb = 0;
        for (int k = -rad; k <= rad; k++) {
            int x = k < 0 ? 0 : (k >= w ? w - 1 : k);
            uint32_t p = row[x];
            sa += (int)((p >> 24) & 0xFF);
            sr += (int)((p >> 16) & 0xFF);
            sg += (int)((p >>  8) & 0xFF);
            sb += (int)(p & 0xFF);
        }
        for (int x = 0; x < w; x++) {
            out[x] = ((uint32_t)(sa * inv + 0.5f) << 24) |
                     ((uint32_t)(sr * inv + 0.5f) << 16) |
                     ((uint32_t)(sg * inv + 0.5f) <<  8) |
                     ((uint32_t)(sb * inv + 0.5f));
            int x_add = x + rad + 1; if (x_add >= w) x_add = w - 1;
            int x_sub = x - rad;     if (x_sub < 0)  x_sub = 0;
            uint32_t pa = row[x_add], ps = row[x_sub];
            sa += (int)((pa >> 24) & 0xFF) - (int)((ps >> 24) & 0xFF);
            sr += (int)((pa >> 16) & 0xFF) - (int)((ps >> 16) & 0xFF);
            sg += (int)((pa >>  8) & 0xFF) - (int)((ps >>  8) & 0xFF);
            sb += (int)(pa & 0xFF)         - (int)(ps & 0xFF);
        }
    }
}

static void box_blur_v(const uint32_t *src, uint32_t *dst, int w, int h, int rad) {
    int diam = rad * 2 + 1;
    float inv = 1.0f / (float)diam;
    for (int x = 0; x < w; x++) {
        int sa = 0, sr = 0, sg = 0, sb = 0;
        for (int k = -rad; k <= rad; k++) {
            int y = k < 0 ? 0 : (k >= h ? h - 1 : k);
            uint32_t p = src[y * w + x];
            sa += (int)((p >> 24) & 0xFF);
            sr += (int)((p >> 16) & 0xFF);
            sg += (int)((p >>  8) & 0xFF);
            sb += (int)(p & 0xFF);
        }
        for (int y = 0; y < h; y++) {
            dst[y * w + x] = ((uint32_t)(sa * inv + 0.5f) << 24) |
                             ((uint32_t)(sr * inv + 0.5f) << 16) |
                             ((uint32_t)(sg * inv + 0.5f) <<  8) |
                             ((uint32_t)(sb * inv + 0.5f));
            int y_add = y + rad + 1; if (y_add >= h) y_add = h - 1;
            int y_sub = y - rad;     if (y_sub < 0)  y_sub = 0;
            uint32_t pa = src[y_add * w + x], ps = src[y_sub * w + x];
            sa += (int)((pa >> 24) & 0xFF) - (int)((ps >> 24) & 0xFF);
            sr += (int)((pa >> 16) & 0xFF) - (int)((ps >> 16) & 0xFF);
            sg += (int)((pa >>  8) & 0xFF) - (int)((ps >>  8) & 0xFF);
            sb += (int)(pa & 0xFF)         - (int)(ps & 0xFF);
        }
    }
}

/* Porter-Duff source-over composite of premultiplied ARGB32 with opacity and horizontal shift */
static void over_shift(uint32_t *dst, const uint32_t *src, int w, int h, int dx, float alpha) {
    uint32_t af = (uint32_t)(alpha * 256.0f + 0.5f);
    for (int y = 0; y < h; y++) {
        uint32_t *drow = dst + y * w;
        const uint32_t *srow = src + y * w;
        for (int x = 0; x < w; x++) {
            int sx = x - dx;
            if (sx < 0 || sx >= w) continue;
            uint32_t sp = srow[sx];
            uint32_t sa = (((sp >> 24) & 0xFF) * af) >> 8;
            if (sa == 0) continue;
            uint32_t sr = (((sp >> 16) & 0xFF) * af) >> 8;
            uint32_t sg = (((sp >>  8) & 0xFF) * af) >> 8;
            uint32_t sb = ((sp & 0xFF) * af) >> 8;

            uint32_t dp = drow[x];
            uint32_t inv = 255 - sa;
            uint32_t oa = sa + ((((dp >> 24) & 0xFF) * inv + 127) / 255);
            uint32_t or_ = sr + ((((dp >> 16) & 0xFF) * inv + 127) / 255);
            uint32_t og = sg + ((((dp >>  8) & 0xFF) * inv + 127) / 255);
            uint32_t ob = sb + (((dp & 0xFF) * inv + 127) / 255);
            if (oa > 255) oa = 255;
            if (or_ > 255) or_ = 255;
            if (og > 255) og = 255;
            if (ob > 255) ob = 255;
            drow[x] = (oa << 24) | (or_ << 16) | (og << 8) | ob;
        }
    }
}

void holo_renderer_init(HoloRenderer *r) {
    memset(r, 0, sizeof(*r));
    r->dirty = 1;
}

void holo_renderer_invalidate(HoloRenderer *r) {
    r->dirty = 1;
}

void holo_renderer_free(HoloRenderer *r) {
    if (r->holo_stack) {
        cairo_surface_destroy(r->holo_stack);
        r->holo_stack = NULL;
    }
}

static void rebuild_holo_stack(HoloRenderer *r, const LogoProject *proj,
                               int target_w, int target_h) {
    const HoloConfig *cfg = &proj->holo;
    int W, H, bx0, by0, bw0, bh0;
    get_base_layout(cfg->layout, &W, &H, &bx0, &by0, &bw0, &bh0);

    double scale = (double)target_w / (double)W;
    int bx = (int)lround(bx0 * scale);
    int by = (int)lround(by0 * scale);
    int bw = (int)lround(bw0 * scale);
    int bh = (int)lround(bh0 * scale);
    if (bw < 1) bw = 1;
    if (bh < 1) bh = 1;

    if (!r->holo_stack || r->bw != bw || r->bh != bh) {
        if (r->holo_stack) cairo_surface_destroy(r->holo_stack);
        r->holo_stack = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, bw, bh);
    }
    r->width = target_w;
    r->height = target_h;
    r->bx = bx; r->by = by; r->bw = bw; r->bh = bh;

    /* 1. Rasterize logo onto source surface sized to (bw x bh), respecting fit & PFP_CIRCLE_BOX */
    cairo_surface_t *src_surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, bw, bh);
    cairo_t *scr = cairo_create(src_surf);

    double ix, iy, iw, ih;
    if (cfg->layout == LAYOUT_PFP && cfg->fit == FIT_CONTAIN) {
        ix = 88.0 * scale - bx;
        iy = 88.0 * scale - by;
        iw = 424.0 * scale;
        ih = 424.0 * scale;
    } else {
        ix = 0.0; iy = 0.0;
        iw = (double)bw; ih = (double)bh;
    }

    double draw_side;
    if (cfg->fit == FIT_COVER) {
        draw_side = fmax(iw, ih);
    } else {
        draw_side = fmin(iw, ih);
    }
    double ox = ix + (iw - draw_side) * 0.5;
    double oy = iy + (ih - draw_side) * 0.5;

    cairo_translate(scr, ox, oy);
    project_draw_logo_cairo(scr, proj, (int)lround(draw_side), (int)lround(draw_side), 0);
    cairo_destroy(scr);
    cairo_surface_flush(src_surf);

    const uint32_t *src_px = (const uint32_t *)cairo_image_surface_get_data(src_surf);
    size_t npix = (size_t)bw * (size_t)bh;

    uint32_t *main_buf = (uint32_t *)calloc(npix, sizeof(uint32_t));
    uint32_t *tmp_buf  = (uint32_t *)calloc(npix, sizeof(uint32_t));
    uint32_t *blur_buf = (uint32_t *)calloc(npix, sizeof(uint32_t));

    double hr = 0.369, hg = 0.965, hb = 1.0;
    parse_hex_rgb(cfg->color, &hr, &hg, &hb);

    /* Output surface pixel pointer */
    cairo_surface_flush(r->holo_stack);
    uint32_t *out_px = (uint32_t *)cairo_image_surface_get_data(r->holo_stack);
    memset(out_px, 0, npix * sizeof(uint32_t));

    /* Chromatic aberration red (-chroma) & blue (+chroma) */
    int ca_px = (int)lround(cfg->chroma * scale);
    if (ca_px > 0) {
        apply_tint_filter(src_px, tmp_buf, bw, bh, 1.0f, 0.15f, 0.25f, (float)cfg->contrast);
        over_shift(out_px, tmp_buf, bw, bh, -ca_px, 0.5f);

        apply_tint_filter(src_px, tmp_buf, bw, bh, 0.2f, 0.35f, 1.0f, (float)cfg->contrast);
        over_shift(out_px, tmp_buf, bw, bh, +ca_px, 0.5f);
    }

    /* Main hologram layer + optional 3-pass separable glow */
    apply_tint_filter(src_px, main_buf, bw, bh, (float)hr, (float)hg, (float)hb, (float)cfg->contrast);

    double glow_scaled = cfg->glow * scale;
    if (glow_scaled > 0.25) {
        int rad = (int)lround(glow_scaled * 1.15);
        if (rad < 1) rad = 1;
        if (rad > 32) rad = 32;
        memcpy(blur_buf, main_buf, npix * sizeof(uint32_t));
        for (int pass = 0; pass < 3; pass++) {
            box_blur_h(blur_buf, tmp_buf, bw, bh, rad);
            box_blur_v(tmp_buf, blur_buf, bw, bh, rad);
        }
        over_shift(out_px, blur_buf, bw, bh, 0, 1.0f);
    }
    over_shift(out_px, main_buf, bw, bh, 0, 1.0f);

    cairo_surface_mark_dirty(r->holo_stack);

    free(main_buf);
    free(tmp_buf);
    free(blur_buf);
    cairo_surface_destroy(src_surf);
    r->dirty = 0;
}

/* Fast deterministic hash for static grain matching feTurbulence aesthetic */
static inline uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

void holo_renderer_draw_frame(HoloRenderer *r, cairo_t *dst_cr,
                              const LogoProject *proj,
                              int target_w, int target_h,
                              double t, int noise_seed, int show_scan) {
    const HoloConfig *cfg = &proj->holo;
    int W, H, bx0, by0, bw0, bh0;
    get_base_layout(cfg->layout, &W, &H, &bx0, &by0, &bw0, &bh0);
    double scale = (double)target_w / (double)W;

    if (r->dirty || !r->holo_stack || r->width != target_w || r->height != target_h) {
        rebuild_holo_stack(r, proj, target_w, target_h);
    }

    int bx = r->bx, by = r->by, bw = r->bw, bh = r->bh;
    double hr = 0.369, hg = 0.965, hb = 1.0;
    double ar = 1.0, ag = 0.36, ab = 0.36;
    parse_hex_rgb(cfg->color, &hr, &hg, &hb);
    parse_hex_rgb(cfg->accent, &ar, &ag, &ab);

    HoloPlan plan;
    holo_make_plan(cfg, bx0, by0, bw0, bh0, &plan);

    /* ---------- Outer background ---------- */
    cairo_save(dst_cr);
    cairo_set_source_rgb(dst_cr, 5.0 / 255.0, 8.0 / 255.0, 12.0 / 255.0);
    cairo_rectangle(dst_cr, 0, 0, target_w, target_h);
    cairo_fill(dst_cr);

    /* ---------- Clipped hologram window ---------- */
    cairo_save(dst_cr);
    cairo_rectangle(dst_cr, bx, by, bw, bh);
    cairo_clip(dst_cr);

    /* Inner vertical gradient (#03141c -> #010609) */
    cairo_pattern_t *bg_pat = cairo_pattern_create_linear(0, by, 0, by + bh);
    cairo_pattern_add_color_stop_rgb(bg_pat, 0.0, 3.0 / 255.0, 20.0 / 255.0, 28.0 / 255.0);
    cairo_pattern_add_color_stop_rgb(bg_pat, 1.0, 1.0 / 255.0,  6.0 / 255.0,  9.0 / 255.0);
    cairo_set_source(dst_cr, bg_pat);
    cairo_rectangle(dst_cr, bx, by, bw, bh);
    cairo_fill(dst_cr);
    cairo_pattern_destroy(bg_pat);

    /* Stepped flicker opacity */
    double flicker = holo_discrete_double(plan.flicker, 10, plan.flicker_dur, t);

    /* Base hologram stack */
    cairo_set_source_surface(dst_cr, r->holo_stack, bx, by);
    cairo_paint_with_alpha(dst_cr, flicker);

    /* Horizontal clipped glitch bands */
    for (int i = 0; i < plan.band_count; i++) {
        const GlitchBand *b = &plan.bands[i];
        int dx0 = holo_discrete_int(b->vals, b->n_vals, b->dur, t);
        double band_y = b->y * scale;
        double band_h = b->h * scale;
        double dx = dx0 * scale;

        cairo_save(dst_cr);
        cairo_rectangle(dst_cr, bx, band_y, bw, band_h);
        cairo_clip(dst_cr);

        /* Dark backing prevents ghosting */
        cairo_set_source_rgba(dst_cr, 2.0 / 255.0, 9.0 / 255.0, 13.0 / 255.0, flicker);
        cairo_rectangle(dst_cr, bx, band_y, bw, band_h);
        cairo_fill(dst_cr);

        cairo_set_source_surface(dst_cr, r->holo_stack, bx + dx, by);
        cairo_paint_with_alpha(dst_cr, flicker);
        cairo_restore(dst_cr);
    }

    /* Rolling 40px scan bar */
    if (show_scan) {
        double y0 = (by0 - 40.0) * scale;
        double y1 = (by0 + bh0) * scale;
        double m = fmod(t, HOLO_LOOP_SEC);
        if (m < 0) m += HOLO_LOOP_SEC;
        double sy = y0 + (y1 - y0) * (m / HOLO_LOOP_SEC);
        cairo_set_source_rgba(dst_cr, hr, hg, hb, 0.09);
        cairo_rectangle(dst_cr, bx, sy, bw, 40.0 * scale);
        cairo_fill(dst_cr);
    }

    /* Scanlines (4px repeating pattern scaled) */
    int pat_h = (int)fmax(2.0, lround(4.0 * scale));
    cairo_surface_t *scan_tile = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 4, pat_h);
    cairo_t *stcr = cairo_create(scan_tile);
    cairo_set_source_rgba(stcr, hr, hg, hb, 0.07);
    cairo_rectangle(stcr, 0, 0, 4, fmax(1.0, 1.0 * scale));
    cairo_fill(stcr);
    cairo_set_source_rgba(stcr, 0.0, 0.0, 0.0, 0.32);
    cairo_rectangle(stcr, 0, pat_h * 0.5, 4, pat_h * 0.5);
    cairo_fill(stcr);
    cairo_destroy(stcr);

    cairo_pattern_t *scan_pat = cairo_pattern_create_for_surface(scan_tile);
    cairo_pattern_set_extend(scan_pat, CAIRO_EXTEND_REPEAT);
    cairo_set_source(dst_cr, scan_pat);
    cairo_rectangle(dst_cr, bx, by, bw, bh);
    cairo_fill(dst_cr);
    cairo_pattern_destroy(scan_pat);
    cairo_surface_destroy(scan_tile);

    /* Procedural static grain noise overlay (tinted to hologram color) */
    if (cfg->noise > 0.005) {
        int nw = bw > 800 ? bw / 2 : bw;
        int nh = bh > 800 ? bh / 2 : bh;
        cairo_surface_t *nsurf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, nw, nh);
        uint32_t *npx = (uint32_t *)cairo_image_surface_get_data(nsurf);
        uint32_t seed_mix = (uint32_t)noise_seed * 2654435761u;
        float n_alpha = (float)cfg->noise;
        for (int y = 0; y < nh; y++) {
            uint32_t row_h = seed_mix ^ ((uint32_t)y * 374761393u);
            uint32_t *row = npx + y * nw;
            for (int x = 0; x < nw; x++) {
                uint32_t hval = hash32(row_h ^ ((uint32_t)x * 668265263u));
                float v = (float)(hval & 0xFF) * (1.0f / 255.0f);
                /* Match feColorMatrix: a = 1.2 * v - 0.45 */
                float a = (1.2f * v - 0.45f) * n_alpha;
                if (a <= 0.0f) {
                    row[x] = 0;
                } else {
                    if (a > 1.0f) a = 1.0f;
                    uint32_t oa = (uint32_t)(a * 255.0f + 0.5f);
                    uint32_t or_ = (uint32_t)(hr * a * 255.0f + 0.5f);
                    uint32_t og = (uint32_t)(hg * a * 255.0f + 0.5f);
                    uint32_t ob = (uint32_t)(hb * a * 255.0f + 0.5f);
                    row[x] = (oa << 24) | (or_ << 16) | (og << 8) | ob;
                }
            }
        }
        cairo_surface_mark_dirty(nsurf);
        cairo_save(dst_cr);
        cairo_translate(dst_cr, bx, by);
        cairo_scale(dst_cr, (double)bw / (double)nw, (double)bh / (double)nh);
        cairo_set_source_surface(dst_cr, nsurf, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(dst_cr), CAIRO_FILTER_NEAREST);
        cairo_paint(dst_cr);
        cairo_restore(dst_cr);
        cairo_surface_destroy(nsurf);
    }

    /* Radial vignette */
    double cx = bx + bw * 0.5;
    double cy = by + bh * 0.5;
    double vr = hypot(bw * 0.5, bh * 0.5) * 1.15;
    cairo_pattern_t *vig = cairo_pattern_create_radial(cx, cy, vr * 0.48, cx, cy, vr);
    cairo_pattern_add_color_stop_rgba(vig, 0.0, 0.0, 0.0, 0.0, 0.0);
    cairo_pattern_add_color_stop_rgba(vig, 1.0, 0.0, 0.0, 0.0, 0.75);
    cairo_set_source(dst_cr, vig);
    cairo_rectangle(dst_cr, bx, by, bw, bh);
    cairo_fill(dst_cr);
    cairo_pattern_destroy(vig);

    cairo_restore(dst_cr); /* end clip */

    /* ---------- Call Frame HUD ---------- */
    if (cfg->layout == LAYOUT_CALL) {
        cairo_save(dst_cr);
        cairo_scale(dst_cr, scale, scale);

        /* Thin outer border */
        cairo_set_source_rgba(dst_cr, hr, hg, hb, 0.35);
        cairo_set_line_width(dst_cr, 1.0);
        cairo_rectangle(dst_cr, bx0 + 0.5, by0 + 0.5, bw0 - 1.0, bh0 - 1.0);
        cairo_stroke(dst_cr);

        /* 4 accent corner brackets */
        double right = bx0 + bw0;
        double bot = by0 + bh0;
        cairo_set_source_rgb(dst_cr, ar, ag, ab);
        cairo_set_line_width(dst_cr, 3.0);
        cairo_move_to(dst_cr, bx0, by0 + 20); cairo_line_to(dst_cr, bx0, by0); cairo_line_to(dst_cr, bx0 + 20, by0);
        cairo_move_to(dst_cr, right - 20, by0); cairo_line_to(dst_cr, right, by0); cairo_line_to(dst_cr, right, by0 + 20);
        cairo_move_to(dst_cr, bx0, bot - 20); cairo_line_to(dst_cr, bx0, bot); cairo_line_to(dst_cr, bx0 + 20, bot);
        cairo_move_to(dst_cr, right - 20, bot); cairo_line_to(dst_cr, right, bot); cairo_line_to(dst_cr, right, bot - 20);
        cairo_stroke(dst_cr);

        /* Header & Caller Name */
        cairo_select_font_face(dst_cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(dst_cr, 14.0);
        cairo_set_source_rgb(dst_cr, ar, ag, ab);
        cairo_move_to(dst_cr, bx0, 62.0);
        cairo_show_text(dst_cr, cfg->header);

        cairo_set_font_size(dst_cr, 28.0);
        cairo_set_source_rgb(dst_cr, hr, hg, hb);
        cairo_move_to(dst_cr, bx0, 98.0);
        cairo_show_text(dst_cr, cfg->name);

        /* 4 signal bars */
        int sig = cfg->signal < 0 ? 0 : (cfg->signal > 100 ? 100 : cfg->signal);
        int filled = (int)ceil((double)sig / 25.0);
        if (filled > 4) filled = 4;
        for (int i = 0; i < 4; i++) {
            double h = 8.0 + i * 6.0;
            cairo_set_source_rgba(dst_cr, ar, ag, ab, i < filled ? 0.9 : 0.2);
            cairo_rectangle(dst_cr, right - 52.0 + i * 13.0, 98.0 - h, 8.0, h);
            cairo_fill(dst_cr);
        }

        /* Accent bars under window */
        cairo_set_source_rgba(dst_cr, ar, ag, ab, 0.8);
        cairo_rectangle(dst_cr, bx0, bot + 10.0, round(bw0 * 0.48), 4.0);
        cairo_fill(dst_cr);
        cairo_set_source_rgba(dst_cr, ar, ag, ab, 0.35);
        cairo_rectangle(dst_cr, round(bx0 + bw0 * 0.5), bot + 10.0, round(bw0 * 0.14), 4.0);
        cairo_fill(dst_cr);

        /* Footer & Signal % */
        cairo_set_font_size(dst_cr, 12.0);
        cairo_set_source_rgb(dst_cr, hr, hg, hb);
        cairo_move_to(dst_cr, bx0, bot + 34.0);
        cairo_show_text(dst_cr, cfg->footer);

        char sig_txt[32];
        snprintf(sig_txt, sizeof(sig_txt), "SIGNAL %d%%", sig);
        cairo_text_extents_t ext;
        cairo_text_extents(dst_cr, sig_txt, &ext);
        cairo_set_source_rgb(dst_cr, ar, ag, ab);
        cairo_move_to(dst_cr, right - ext.width - ext.x_bearing, bot + 34.0);
        cairo_show_text(dst_cr, sig_txt);

        cairo_restore(dst_cr);
    }

    cairo_restore(dst_cr);
}

/* ============================================================================
 * SVG Exporters (Raw Vector Logo SVG & holocall.py-identical Animated SVG)
 * ========================================================================== */

char *project_build_raw_svg(const LogoProject *proj) {
    StrBuf sb;
    sb_init(&sb);
    sb_printf(&sb,
              "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 %d %d\" width=\"%d\" height=\"%d\">\n",
              LOGO_CANVAS_SIZE, LOGO_CANVAS_SIZE, LOGO_CANVAS_SIZE, LOGO_CANVAS_SIZE);

    if (proj->bg_color[0]) {
        sb_printf(&sb, "  <rect width=\"%d\" height=\"%d\" fill=\"%s\"/>\n",
                  LOGO_CANVAS_SIZE, LOGO_CANVAS_SIZE, proj->bg_color);
    }

    for (int i = 0; i < proj->layer_count; i++) {
        const Layer *l = &proj->layers[i];
        if (!l->visible || l->opacity <= 0.001) continue;

        double sx = (l->sx < 1.0 ? 1.0 : l->sx) * (l->flip_h ? -1.0 : 1.0);
        double sy = (l->sy < 1.0 ? 1.0 : l->sy) * (l->flip_v ? -1.0 : 1.0);
        double avg_s = (fabs(sx) + fabs(sy)) * 0.5;
        double sw_norm = (l->stroke_width * 100.0) / (avg_s > 1.0 ? avg_s : 1.0);

        sb_printf(&sb, "  <g transform=\"translate(%.2f,%.2f) rotate(%.2f) scale(%.4f,%.4f)\" opacity=\"%.3f\">\n",
                  l->x, l->y, l->angle, sx / 100.0, sy / 100.0, l->opacity);

        if (strcmp(l->symbol_id, "text") == 0) {
            const char *txt = l->text[0] ? l->text : "CYBER";
            const char *fill_c = (l->style == STYLE_OUTLINE) ? "none" : l->color;
            const char *strk_c = (l->style == STYLE_FILL) ? "none"
                               : (l->style == STYLE_OUTLINE) ? l->color : l->stroke_color;
            sb_printf(&sb,
                      "    <text x=\"0\" y=\"0\" text-anchor=\"middle\" dominant-baseline=\"central\" "
                      "font-family=\"'Rajdhani','Orbitron','Arial Narrow',sans-serif\" font-weight=\"bold\" "
                      "font-size=\"92\" fill=\"%s\" stroke=\"%s\" stroke-width=\"%.2f\">",
                      fill_c, strk_c, sw_norm);
            sb_append_xml_escaped(&sb, txt);
            sb_puts(&sb, "</text>\n");
        } else {
            const SymbolDef *sym = symbols_find(l->symbol_id);
            if (!sym) sym = symbols_get(0);
            if (sym->fill_path && sym->fill_path[0]) {
                const char *fill_c = (l->style == STYLE_OUTLINE) ? "none" : l->color;
                const char *strk_c = (l->style == STYLE_FILL) ? "none"
                                   : (l->style == STYLE_OUTLINE) ? l->color : l->stroke_color;
                sb_printf(&sb,
                          "    <path d=\"%s\" fill-rule=\"evenodd\" fill=\"%s\" stroke=\"%s\" "
                          "stroke-width=\"%.2f\" stroke-linecap=\"round\" stroke-linejoin=\"miter\"/>\n",
                          sym->fill_path, fill_c, strk_c, sw_norm);
            }
            if (sym->stroke_path && sym->stroke_path[0]) {
                double sw = sym->default_stroke > 0 ? sym->default_stroke : sw_norm;
                if (l->style == STYLE_OUTLINE) sw = fmax(2.5, sw_norm);
                const char *sc = (l->style == STYLE_BOTH && sym->fill_path && sym->fill_path[0])
                               ? l->stroke_color : l->color;
                sb_printf(&sb,
                          "    <path d=\"%s\" fill=\"none\" stroke=\"%s\" stroke-width=\"%.2f\" "
                          "stroke-linecap=\"round\" stroke-linejoin=\"miter\"/>\n",
                          sym->stroke_path, sc, sw);
            }
        }
        sb_puts(&sb, "  </g>\n");
    }

    sb_puts(&sb, "</svg>\n");
    return sb.data;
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
    const HoloConfig *o = &proj->holo;
    int W, H, bx, by, bw, bh;
    get_base_layout(o->layout, &W, &H, &bx, &by, &bw, &bh);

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

    char *raw_svg = project_build_raw_svg(proj);
    char *b64 = base64_encode((const uint8_t *)raw_svg, strlen(raw_svg));
    free(raw_svg);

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
        int sig = o->signal < 0 ? 0 : (o->signal > 100 ? 100 : o->signal);
        int filled = (int)ceil((double)sig / 25.0);
        if (filled > 4) filled = 4;

        sb_printf(&sb, "<rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"%d\" fill=\"none\" stroke=\"%s\" stroke-opacity=\"0.35\"/>\n",
                  bx, by, bw, bh, holo_css);
        sb_printf(&sb, "<g stroke=\"%s\" stroke-width=\"3\" fill=\"none\">\n", o->accent);
        sb_printf(&sb, "<path d=\"M%d,%d V%d H%d\"/><path d=\"M%d,%d H%d V%d\"/>\n",
                  bx, by + 20, by, bx + 20, r - 20, by, r, by + 20);
        sb_printf(&sb, "<path d=\"M%d,%d V%d H%d\"/><path d=\"M%d,%d H%d V%d\"/>\n</g>\n",
                  bx, bb - 20, bb, bx + 20, r - 20, bb, r, bb - 20);
        sb_puts(&sb, "<g font-family=\"'Rajdhani','Orbitron','Arial Narrow',sans-serif\" font-weight=\"bold\">\n");
        sb_printf(&sb, "<text x=\"%d\" y=\"62\" font-size=\"14\" letter-spacing=\"4\" fill=\"%s\">", bx, o->accent);
        sb_append_xml_escaped(&sb, o->header);
        sb_puts(&sb, "</text>\n");
        sb_printf(&sb, "<text x=\"%d\" y=\"98\" font-size=\"30\" letter-spacing=\"3\" fill=\"%s\">", bx, holo_css);
        sb_append_xml_escaped(&sb, o->name);
        sb_puts(&sb, "</text>\n</g>\n");

        for (int i = 0; i < 4; i++) {
            int h = 8 + i * 6;
            sb_printf(&sb, "<rect x=\"%d\" y=\"%d\" width=\"8\" height=\"%d\" fill=\"%s\" opacity=\"%s\"/>\n",
                      r - 52 + i * 13, 98 - h, h, o->accent, i < filled ? "0.9" : "0.2");
        }
        sb_printf(&sb, "<rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"4\" fill=\"%s\" opacity=\"0.8\"/>\n",
                  bx, bb + 10, (int)lround(bw * 0.48), o->accent);
        sb_printf(&sb, "<rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"4\" fill=\"%s\" opacity=\"0.35\"/>\n",
                  (int)lround(bx + bw * 0.5), bb + 10, (int)lround(bw * 0.14), o->accent);
        sb_puts(&sb, "<g font-family=\"'Rajdhani','Orbitron','Arial Narrow',sans-serif\" font-size=\"12\" font-weight=\"bold\" letter-spacing=\"2\">\n");
        sb_printf(&sb, "<text x=\"%d\" y=\"%d\" fill=\"%s\">", bx, bb + 34, holo_css);
        sb_append_xml_escaped(&sb, o->footer);
        sb_puts(&sb, "</text>\n");
        sb_printf(&sb, "<text x=\"%d\" y=\"%d\" text-anchor=\"end\" fill=\"%s\">SIGNAL %d%%</text>\n</g>\n",
                  r, bb + 34, o->accent, sig);
    }

    sb_puts(&sb, "</svg>\n");
    return sb.data;
}

static int write_text_file(const char *path, const char *txt, char *errbuf, size_t errsz) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        if (errbuf) snprintf(errbuf, errsz, "Cannot write file: %s", path);
        return 0;
    }
    size_t len = strlen(txt);
    size_t nw = fwrite(txt, 1, len, f);
    fclose(f);
    if (nw != len) {
        if (errbuf) snprintf(errbuf, errsz, "Short write on file: %s", path);
        return 0;
    }
    return 1;
}

int export_raw_logo_svg(const LogoProject *proj, const char *path, char *errbuf, size_t errsz) {
    char *svg = project_build_raw_svg(proj);
    int ok = write_text_file(path, svg, errbuf, errsz);
    free(svg);
    return ok;
}

int export_holocall_svg(const LogoProject *proj, const char *path, char *errbuf, size_t errsz) {
    char *svg = project_build_holocall_svg(proj);
    int ok = write_text_file(path, svg, errbuf, errsz);
    free(svg);
    return ok;
}

int export_raw_logo_png(const LogoProject *proj, int size, const char *path, char *errbuf, size_t errsz) {
    if (size < 64) size = 64;
    if (size > 4096) size = 4096;
    cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t *cr = cairo_create(surf);
    project_draw_logo_cairo(cr, proj, size, size, 1);
    cairo_destroy(cr);
    cairo_status_t st = cairo_surface_write_to_png(surf, path);
    cairo_surface_destroy(surf);
    if (st != CAIRO_STATUS_SUCCESS) {
        if (errbuf) snprintf(errbuf, errsz, "PNG write failed: %s", cairo_status_to_string(st));
        return 0;
    }
    return 1;
}

int export_holocall_png(const LogoProject *proj, const char *path, char *errbuf, size_t errsz) {
    int w, h;
    holo_layout_dimensions(proj->holo.layout, proj->holo.size, &w, &h);
    cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t *cr = cairo_create(surf);

    HoloRenderer ren;
    holo_renderer_init(&ren);
    holo_renderer_draw_frame(&ren, cr, proj, w, h, 0.0, proj->holo.seed, 0);
    holo_renderer_free(&ren);
    cairo_destroy(cr);

    cairo_status_t st = cairo_surface_write_to_png(surf, path);
    cairo_surface_destroy(surf);
    if (st != CAIRO_STATUS_SUCCESS) {
        if (errbuf) snprintf(errbuf, errsz, "PNG write failed: %s", cairo_status_to_string(st));
        return 0;
    }
    return 1;
}

/* ============================================================================
 * Built-in Pure-C GIF89a Fallback Encoder (zero external deps if no ffmpeg)
 * 63-color uniform/adapted palette + Bayer 4x4 + Diff Rect + LZW
 * ========================================================================== */

static void gif_lzw_write(FILE *f, const uint8_t *indices, int count, int min_code_size) {
    const int CC = 1 << min_code_size;
    const int EOI = CC + 1;
    const int TSIZE = 8192;
    const int MASK = TSIZE - 1;
    int32_t *keys = (int32_t *)malloc(TSIZE * sizeof(int32_t));
    int32_t *vals = (int32_t *)malloc(TSIZE * sizeof(int32_t));
    for (int i = 0; i < TSIZE; i++) keys[i] = -1;

    uint8_t block[255];
    int blen = 0;
    uint32_t bitbuf = 0;
    int bitcnt = 0;

    #define FLUSH_BLK() do { if (blen > 0) { fputc(blen, f); fwrite(block, 1, blen, f); blen = 0; } } while (0)
    #define PUT_BITS(code, sz) do { \
        bitbuf |= ((uint32_t)(code) << bitcnt); \
        bitcnt += (sz); \
        while (bitcnt >= 8) { \
            block[blen++] = (uint8_t)(bitbuf & 0xFF); \
            if (blen == 255) FLUSH_BLK(); \
            bitbuf >>= 8; \
            bitcnt -= 8; \
        } \
    } while (0)

    fputc(min_code_size, f);
    int code_size = min_code_size + 1;
    int next_code = EOI + 1;
    PUT_BITS(CC, code_size);

    if (count > 0) {
        int prefix = indices[0];
        for (int i = 1; i < count; i++) {
            int c = indices[i];
            int k = (prefix << 8) | c;
            int slot = ((prefix << 5) ^ c) & MASK;
            int found = -1;
            while (keys[slot] != -1) {
                if (keys[slot] == k) { found = vals[slot]; break; }
                slot = (slot + 1) & MASK;
            }
            if (found != -1) {
                prefix = found;
            } else {
                PUT_BITS(prefix, code_size);
                if (next_code < 4096) {
                    if (next_code == (1 << code_size) && code_size < 12) code_size++;
                    keys[slot] = k;
                    vals[slot] = next_code++;
                } else {
                    PUT_BITS(CC, code_size);
                    for (int t = 0; t < TSIZE; t++) keys[t] = -1;
                    next_code = EOI + 1;
                    code_size = min_code_size + 1;
                }
                prefix = c;
            }
        }
        PUT_BITS(prefix, code_size);
        if (next_code == (1 << code_size) && code_size < 12) code_size++;
    }

    PUT_BITS(EOI, code_size);
    if (bitcnt > 0) block[blen++] = (uint8_t)(bitbuf & 0xFF);
    FLUSH_BLK();
    fputc(0, f);

    #undef FLUSH_BLK
    #undef PUT_BITS
    free(keys);
    free(vals);
}

static int export_gif_builtin_fallback(const LogoProject *proj, const char *path,
                                       ExportProgressFn progress_cb, void *userdata,
                                       char *errbuf, size_t errsz) {
    static const float BAYER4[16] = {
        -7.5f,  0.5f, -5.5f,  2.5f,
         4.5f, -3.5f,  6.5f, -1.5f,
        -4.5f,  3.5f, -6.5f,  1.5f,
         7.5f, -0.5f,  5.5f, -2.5f
    };

    const HoloConfig *cfg = &proj->holo;
    int w, h;
    holo_layout_dimensions(cfg->layout, cfg->gif_size, &w, &h);
    int fps = cfg->fps > 0 ? cfg->fps : 12;
    int nframes = (int)lround(HOLO_LOOP_SEC * fps);
    if (nframes < 1) nframes = 1;

    /* Build a compact 63-color hologram-tuned palette (index 63 = transparent):
       32 shades of primary holo color, 16 shades of accent color, 15 grayscale/chroma tones */
    uint8_t pal[64 * 3];
    memset(pal, 0, sizeof(pal));
    double hr = 0.369, hg = 0.965, hb = 1.0;
    double ar = 1.0, ag = 0.36, ab = 0.36;
    parse_hex_rgb(cfg->color, &hr, &hg, &hb);
    parse_hex_rgb(cfg->accent, &ar, &ag, &ab);

    int pi = 0;
    for (int i = 0; i < 32; i++) {
        double f = (double)i / 31.0;
        double boost = f > 0.78 ? (f - 0.78) / 0.22 * 0.5 : 0.0;
        pal[pi * 3 + 0] = clamp_u8((int)lround((hr * f + boost) * 255.0));
        pal[pi * 3 + 1] = clamp_u8((int)lround((hg * f + boost) * 255.0));
        pal[pi * 3 + 2] = clamp_u8((int)lround((hb * f + boost) * 255.0));
        pi++;
    }
    for (int i = 0; i < 16; i++) {
        double f = (double)(i + 1) / 16.0;
        pal[pi * 3 + 0] = clamp_u8((int)lround(ar * f * 255.0));
        pal[pi * 3 + 1] = clamp_u8((int)lround(ag * f * 255.0));
        pal[pi * 3 + 2] = clamp_u8((int)lround(ab * f * 255.0));
        pi++;
    }
    /* Chroma red & blue ramps + dark bg shades */
    static const uint8_t EXTRA[15][3] = {
        {5,8,12}, {3,20,28}, {1,6,9}, {2,9,13}, {16,32,44},
        {90,15,24}, {170,26,42}, {245,38,64},
        {24,42,120}, {40,70,200}, {52,90,255},
        {80,80,80}, {140,140,140}, {200,200,200}, {255,255,255}
    };
    for (int i = 0; i < 15; i++) {
        pal[pi * 3 + 0] = EXTRA[i][0];
        pal[pi * 3 + 1] = EXTRA[i][1];
        pal[pi * 3 + 2] = EXTRA[i][2];
        pi++;
    }

    /* 5-5-5 lookup cache */
    uint8_t *cache = (uint8_t *)malloc(32768);
    memset(cache, 255, 32768);

    FILE *f = fopen(path, "wb");
    if (!f) {
        free(cache);
        if (errbuf) snprintf(errbuf, errsz, "Cannot write GIF file: %s", path);
        return 0;
    }

    uint8_t hdr[13] = {
        'G','I','F','8','9','a',
        (uint8_t)(w & 0xFF), (uint8_t)((w >> 8) & 0xFF),
        (uint8_t)(h & 0xFF), (uint8_t)((h >> 8) & 0xFF),
        0xF5, 0x00, 0x00
    };
    fwrite(hdr, 1, 13, f);
    fwrite(pal, 1, 64 * 3, f);

    uint8_t netscape[19] = {
        0x21, 0xFF, 0x0B,
        'N','E','T','S','C','A','P','E','2','.','0',
        0x03, 0x01, 0x00, 0x00, 0x00
    };
    fwrite(netscape, 1, 19, f);

    cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t *cr = cairo_create(surf);
    HoloRenderer ren;
    holo_renderer_init(&ren);

    int npix = w * h;
    uint8_t *prev = (uint8_t *)calloc((size_t)npix, 1);
    uint8_t *curr = (uint8_t *)calloc((size_t)npix, 1);
    uint8_t *rect = (uint8_t *)calloc((size_t)npix, 1);

    for (int i = 0; i < nframes; i++) {
        double t = (double)i / (double)fps;
        holo_renderer_draw_frame(&ren, cr, proj, w, h, t, cfg->seed + i / 10, 1);
        cairo_surface_flush(surf);

        const uint32_t *px = (const uint32_t *)cairo_image_surface_get_data(surf);
        for (int y = 0; y < h; y++) {
            int brow = (y & 3) << 2;
            for (int x = 0; x < w; x++) {
                int idx = y * w + x;
                uint32_t c = px[idx];
                float d = BAYER4[brow | (x & 3)];
                int rr = clamp_u8((int)(((c >> 16) & 0xFF) + d));
                int gg = clamp_u8((int)(((c >>  8) & 0xFF) + d));
                int bb = clamp_u8((int)((c & 0xFF) + d));
                int key = ((rr >> 3) << 10) | ((gg >> 3) << 5) | (bb >> 3);
                uint8_t ci = cache[key];
                if (ci == 255) {
                    int best = 0, bestd = 1 << 30;
                    for (int k = 0; k < 63; k++) {
                        int dr = rr - pal[k * 3 + 0];
                        int dg = gg - pal[k * 3 + 1];
                        int db = bb - pal[k * 3 + 2];
                        int dist = dr * dr * 2 + dg * dg * 4 + db * db;
                        if (dist < bestd) { bestd = dist; best = k; }
                    }
                    ci = (uint8_t)best;
                    cache[key] = ci;
                }
                curr[idx] = ci;
            }
        }

        int fx = 0, fy = 0, fw = w, fh = h;
        const uint8_t *out_idx = curr;
        int use_tr = (i > 0);
        if (!use_tr) {
            memcpy(prev, curr, (size_t)npix);
        } else {
            int minx = w, miny = h, maxx = -1, maxy = -1;
            for (int y = 0; y < h; y++) {
                for (int x = 0; x < w; x++) {
                    int idx = y * w + x;
                    if (curr[idx] != prev[idx]) {
                        if (x < minx) minx = x;
                        if (x > maxx) maxx = x;
                        if (y < miny) miny = y;
                        if (y > maxy) maxy = y;
                    }
                }
            }
            if (maxx < minx) {
                fx = 0; fy = 0; fw = 1; fh = 1;
                rect[0] = 63;
                out_idx = rect;
            } else {
                fx = minx; fy = miny; fw = maxx - minx + 1; fh = maxy - miny + 1;
                int p = 0;
                for (int y = fy; y < fy + fh; y++) {
                    for (int x = fx; x < fx + fw; x++) {
                        int idx = y * w + x;
                        if (curr[idx] == prev[idx]) {
                            rect[p++] = 63;
                        } else {
                            prev[idx] = curr[idx];
                            rect[p++] = curr[idx];
                        }
                    }
                }
                out_idx = rect;
            }
        }

        int delay = (int)lround(((double)(i + 1) * 100.0) / fps) - (int)lround(((double)i * 100.0) / fps);
        if (delay < 2) delay = 2;
        uint8_t gce[8] = {
            0x21, 0xF9, 0x04,
            (uint8_t)(use_tr ? 0x05 : 0x04),
            (uint8_t)(delay & 0xFF), (uint8_t)((delay >> 8) & 0xFF),
            (uint8_t)(use_tr ? 63 : 0), 0x00
        };
        fwrite(gce, 1, 8, f);

        uint8_t idesc[10] = {
            0x2C,
            (uint8_t)(fx & 0xFF), (uint8_t)((fx >> 8) & 0xFF),
            (uint8_t)(fy & 0xFF), (uint8_t)((fy >> 8) & 0xFF),
            (uint8_t)(fw & 0xFF), (uint8_t)((fw >> 8) & 0xFF),
            (uint8_t)(fh & 0xFF), (uint8_t)((fh >> 8) & 0xFF),
            0x00
        };
        fwrite(idesc, 1, 10, f);
        gif_lzw_write(f, out_idx, fw * fh, 6);

        if (progress_cb) progress_cb((double)(i + 1) / (double)nframes, userdata);
    }

    fputc(0x3B, f);
    fclose(f);

    free(prev);
    free(curr);
    free(rect);
    free(cache);
    holo_renderer_free(&ren);
    cairo_destroy(cr);
    cairo_surface_destroy(surf);
    return 1;
}

/* Primary fast path: pipe raw BGRA frames directly to ffmpeg via cross-platform GIO GSubprocess (~0.15s!) */
int export_holocall_gif(const LogoProject *proj, const char *path,
                        ExportProgressFn progress_cb, void *userdata,
                        char *errbuf, size_t errsz) {
    char *ffmpeg_bin = g_find_program_in_path("ffmpeg");
    if (!ffmpeg_bin) {
        return export_gif_builtin_fallback(proj, path, progress_cb, userdata, errbuf, errsz);
    }

    const HoloConfig *cfg = &proj->holo;
    int w, h;
    holo_layout_dimensions(cfg->layout, cfg->gif_size, &w, &h);
    int fps = cfg->fps > 0 ? cfg->fps : 12;
    int nframes = (int)lround(HOLO_LOOP_SEC * fps);
    if (nframes < 1) nframes = 1;

    char size_arg[32], fps_arg[16];
    snprintf(size_arg, sizeof(size_arg), "%dx%d", w, h);
    snprintf(fps_arg, sizeof(fps_arg), "%d", fps);

    const char *vf =
        "split[a][b];[a]palettegen=max_colors=64:stats_mode=diff[p];"
        "[b][p]paletteuse=dither=bayer:bayer_scale=5:diff_mode=rectangle";

    GError *gerr = NULL;
    GSubprocess *proc = g_subprocess_new(
        G_SUBPROCESS_FLAGS_STDIN_PIPE, &gerr,
        ffmpeg_bin,
        "-y", "-loglevel", "error",
        "-f", "rawvideo", "-pix_fmt", "bgra",
        "-s", size_arg, "-r", fps_arg, "-i", "-",
        "-vf", vf, "-loop", "0", path,
        NULL);
    g_free(ffmpeg_bin);

    if (!proc) {
        if (gerr) g_error_free(gerr);
        return export_gif_builtin_fallback(proj, path, progress_cb, userdata, errbuf, errsz);
    }

    GOutputStream *stdin_stream = g_subprocess_get_stdin_pipe(proc);
    cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t *cr = cairo_create(surf);
    int stride = cairo_image_surface_get_stride(surf);
    size_t row_bytes = (size_t)w * 4;

    HoloRenderer ren;
    holo_renderer_init(&ren);

    int write_ok = 1;
    for (int i = 0; i < nframes && write_ok; i++) {
        double t = (double)i / (double)fps;
        holo_renderer_draw_frame(&ren, cr, proj, w, h, t, cfg->seed + i / 10, 1);
        cairo_surface_flush(surf);

        const uint8_t *data = cairo_image_surface_get_data(surf);
        for (int y = 0; y < h; y++) {
            const uint8_t *row = data + (size_t)y * (size_t)stride;
            if (!g_output_stream_write_all(stdin_stream, row, row_bytes, NULL, NULL, &gerr)) {
                write_ok = 0;
                break;
            }
        }
        if (progress_cb) progress_cb((double)(i + 1) / (double)(nframes + 2), userdata);
    }

    g_output_stream_close(stdin_stream, NULL, NULL);
    holo_renderer_free(&ren);
    cairo_destroy(cr);
    cairo_surface_destroy(surf);

    gboolean proc_ok = g_subprocess_wait_check(proc, NULL, write_ok ? &gerr : NULL);
    g_object_unref(proc);
    if (progress_cb) progress_cb(1.0, userdata);

    if (!write_ok || !proc_ok) {
        if (errbuf) {
            snprintf(errbuf, errsz, "ffmpeg GIF encoding failed: %s",
                     gerr ? gerr->message : "unknown error");
        }
        if (gerr) g_error_free(gerr);
        return 0;
    }
    if (gerr) g_error_free(gerr);
    return 1;
}
