#include "holo_render.h"
#include "symbols.h"

#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Layout geometry (exact match to holocall.py)
 * ========================================================================== */

void holo_get_base_layout(HoloLayout layout, int *W, int *H, int *bx, int *by, int *bw, int *bh) {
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
    holo_get_base_layout(layout, &W, &H, &bx, &by, &bw, &bh);
    if (target_w < HOLO_MIN_SIZE) target_w = HOLO_MIN_SIZE;
    if (target_w > HOLO_MAX_SIZE) target_w = HOLO_MAX_SIZE;
    *out_w = target_w;
    *out_h = (int)lround((double)target_w * (double)H / (double)W);
}

/* ============================================================================
 * Fast Native C Hologram Filter Pipeline (matches holocall.py SVG filters)
 * ========================================================================== */

static inline float clamp01(float v) {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

static void apply_tint_filter(const uint32_t *src, uint32_t *dst, size_t w, size_t h,
                              float tr, float tg, float tb, float contrast) {
    float inter = (1.0f - contrast) * 0.5f;
    size_t n = w * h;
    for (size_t i = 0; i < n; i++) {
        uint32_t px = src[i];
        uint32_t a8 = (px >> 24) & 0xFFu;
        if (a8 == 0) {
            dst[i] = 0;
            continue;
        }
        float inv_a = 1.0f / (float)a8;
        float r = ((px >> 16) & 0xFFu) * inv_a;
        float g = ((px >>  8) & 0xFFu) * inv_a;
        float b = (px & 0xFFu) * inv_a;

        r = clamp01(r * contrast + inter);
        g = clamp01(g * contrast + inter);
        b = clamp01(b * contrast + inter);

        float lum = 0.2126f * r + 0.7152f * g + 0.0722f * b;
        float out_r = clamp01(tr * lum * 1.3f);
        float out_g = clamp01(tg * lum * 1.3f);
        float out_b = clamp01(tb * lum * 1.3f);
        float src_a = (float)a8 * (1.0f / 255.0f);
        float out_a = clamp01(lum * 1.6f + 0.06f) * src_a;

        uint32_t oa  = (uint32_t)(out_a * 255.0f + 0.5f);
        uint32_t or_ = (uint32_t)(out_r * out_a * 255.0f + 0.5f);
        uint32_t og  = (uint32_t)(out_g * out_a * 255.0f + 0.5f);
        uint32_t ob  = (uint32_t)(out_b * out_a * 255.0f + 0.5f);
        dst[i] = (oa << 24) | (or_ << 16) | (og << 8) | ob;
    }
}

static void box_blur_h(const uint32_t *src, uint32_t *dst, int w, int h, int rad) {
    int diam = rad * 2 + 1;
    float inv = 1.0f / (float)diam;
    for (int y = 0; y < h; y++) {
        const uint32_t *row = src + (size_t)y * (size_t)w;
        uint32_t *out = dst + (size_t)y * (size_t)w;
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
            uint32_t p = src[(size_t)y * (size_t)w + (size_t)x];
            sa += (int)((p >> 24) & 0xFF);
            sr += (int)((p >> 16) & 0xFF);
            sg += (int)((p >>  8) & 0xFF);
            sb += (int)(p & 0xFF);
        }
        for (int y = 0; y < h; y++) {
            dst[(size_t)y * (size_t)w + (size_t)x] =
                ((uint32_t)(sa * inv + 0.5f) << 24) |
                ((uint32_t)(sr * inv + 0.5f) << 16) |
                ((uint32_t)(sg * inv + 0.5f) <<  8) |
                ((uint32_t)(sb * inv + 0.5f));
            int y_add = y + rad + 1; if (y_add >= h) y_add = h - 1;
            int y_sub = y - rad;     if (y_sub < 0)  y_sub = 0;
            uint32_t pa = src[(size_t)y_add * (size_t)w + (size_t)x];
            uint32_t ps = src[(size_t)y_sub * (size_t)w + (size_t)x];
            sa += (int)((pa >> 24) & 0xFF) - (int)((ps >> 24) & 0xFF);
            sr += (int)((pa >> 16) & 0xFF) - (int)((ps >> 16) & 0xFF);
            sg += (int)((pa >>  8) & 0xFF) - (int)((ps >>  8) & 0xFF);
            sb += (int)(pa & 0xFF)         - (int)(ps & 0xFF);
        }
    }
}

static void over_shift(uint32_t *dst, const uint32_t *src, int w, int h, int dx, float alpha) {
    uint32_t af = (uint32_t)(alpha * 256.0f + 0.5f);
    for (int y = 0; y < h; y++) {
        uint32_t *drow = dst + (size_t)y * (size_t)w;
        const uint32_t *srow = src + (size_t)y * (size_t)w;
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
            uint32_t oa  = sa + ((((dp >> 24) & 0xFF) * inv + 127) / 255);
            uint32_t or_ = sr + ((((dp >> 16) & 0xFF) * inv + 127) / 255);
            uint32_t og  = sg + ((((dp >>  8) & 0xFF) * inv + 127) / 255);
            uint32_t ob  = sb + (((dp & 0xFF) * inv + 127) / 255);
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
    if (!r) return;
    r->dirty = 1;
    r->plan_valid = 0;
}

void holo_renderer_free(HoloRenderer *r) {
    if (!r) return;
    if (r->holo_stack) { cairo_surface_destroy(r->holo_stack); r->holo_stack = NULL; }
    if (r->scan_pat)   { cairo_pattern_destroy(r->scan_pat);   r->scan_pat = NULL; }
    if (r->noise_surf) { cairo_surface_destroy(r->noise_surf); r->noise_surf = NULL; }
    r->plan_valid = 0;
}

static int rebuild_holo_stack(HoloRenderer *r, const LogoProject *proj,
                              int target_w, int target_h) {
    HoloConfig cfg_local = proj->holo;
    holo_config_clamp(&cfg_local);
    const HoloConfig *cfg = &cfg_local;

    int W, H, bx0, by0, bw0, bh0;
    holo_get_base_layout(cfg->layout, &W, &H, &bx0, &by0, &bw0, &bh0);

    double scale = (double)target_w / (double)W;
    int bx = (int)lround(bx0 * scale);
    int by = (int)lround(by0 * scale);
    int bw = (int)lround(bw0 * scale);
    int bh = (int)lround(bh0 * scale);
    if (bw < 1) bw = 1;
    if (bh < 1) bh = 1;
    if (bw > HOLO_MAX_SIZE) bw = HOLO_MAX_SIZE;
    if (bh > (HOLO_MAX_SIZE * 2)) bh = HOLO_MAX_SIZE * 2;

    if (!r->holo_stack || r->bw != bw || r->bh != bh) {
        if (r->holo_stack) cairo_surface_destroy(r->holo_stack);
        r->holo_stack = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, bw, bh);
        if (cairo_surface_status(r->holo_stack) != CAIRO_STATUS_SUCCESS) {
            cairo_surface_destroy(r->holo_stack);
            r->holo_stack = NULL;
            return 0;
        }
    }
    r->width = target_w;
    r->height = target_h;
    r->bx = bx; r->by = by; r->bw = bw; r->bh = bh;

    cairo_surface_t *src_surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, bw, bh);
    if (cairo_surface_status(src_surf) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(src_surf);
        return 0;
    }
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

    double draw_side = (cfg->fit == FIT_COVER) ? fmax(iw, ih) : fmin(iw, ih);
    double ox = ix + (iw - draw_side) * 0.5;
    double oy = iy + (ih - draw_side) * 0.5;

    cairo_translate(scr, ox, oy);
    project_draw_logo_cairo(scr, proj, (int)lround(draw_side), (int)lround(draw_side), 0);
    cairo_destroy(scr);
    cairo_surface_flush(src_surf);

    const uint32_t *src_px = (const uint32_t *)cairo_image_surface_get_data(src_surf);
    uint32_t *out_px = (uint32_t *)cairo_image_surface_get_data(r->holo_stack);
    if (!src_px || !out_px || (size_t)bw > SIZE_MAX / (size_t)bh) {
        cairo_surface_destroy(src_surf);
        return 0;
    }
    size_t npix = (size_t)bw * (size_t)bh;

    uint32_t *main_buf = (uint32_t *)calloc(npix, sizeof(uint32_t));
    uint32_t *tmp_buf  = (uint32_t *)calloc(npix, sizeof(uint32_t));
    uint32_t *blur_buf = (uint32_t *)calloc(npix, sizeof(uint32_t));
    if (!main_buf || !tmp_buf || !blur_buf) {
        free(main_buf); free(tmp_buf); free(blur_buf);
        cairo_surface_destroy(src_surf);
        return 0;
    }

    double hr = 0.369, hg = 0.965, hb = 1.0;
    parse_hex_rgb(cfg->color, &hr, &hg, &hb);

    cairo_surface_flush(r->holo_stack);
    memset(out_px, 0, npix * sizeof(uint32_t));

    int ca_px = (int)lround(cfg->chroma * scale);
    if (ca_px > 0) {
        apply_tint_filter(src_px, tmp_buf, (size_t)bw, (size_t)bh, 1.0f, 0.15f, 0.25f, (float)cfg->contrast);
        over_shift(out_px, tmp_buf, bw, bh, -ca_px, 0.5f);

        apply_tint_filter(src_px, tmp_buf, (size_t)bw, (size_t)bh, 0.2f, 0.35f, 1.0f, (float)cfg->contrast);
        over_shift(out_px, tmp_buf, bw, bh, +ca_px, 0.5f);
    }

    apply_tint_filter(src_px, main_buf, (size_t)bw, (size_t)bh, (float)hr, (float)hg, (float)hb, (float)cfg->contrast);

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
    return 1;
}

static inline uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static cairo_pattern_t *get_cached_scan_pattern(HoloRenderer *r, double scale,
                                                const char *color_hex,
                                                double hr, double hg, double hb) {
    int pat_h = (int)fmax(2.0, lround(4.0 * scale));
    if (r->scan_pat && r->scan_pat_h == pat_h && strcmp(r->scan_color, color_hex) == 0) {
        return r->scan_pat;
    }
    if (r->scan_pat) {
        cairo_pattern_destroy(r->scan_pat);
        r->scan_pat = NULL;
    }
    cairo_surface_t *scan_tile = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 4, pat_h);
    if (cairo_surface_status(scan_tile) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(scan_tile);
        return NULL;
    }
    cairo_t *stcr = cairo_create(scan_tile);
    cairo_set_source_rgba(stcr, hr, hg, hb, 0.07);
    cairo_rectangle(stcr, 0, 0, 4, fmax(1.0, 1.0 * scale));
    cairo_fill(stcr);
    cairo_set_source_rgba(stcr, 0.0, 0.0, 0.0, 0.32);
    cairo_rectangle(stcr, 0, pat_h * 0.5, 4, pat_h * 0.5);
    cairo_fill(stcr);
    cairo_destroy(stcr);

    r->scan_pat = cairo_pattern_create_for_surface(scan_tile);
    cairo_pattern_set_extend(r->scan_pat, CAIRO_EXTEND_REPEAT);
    cairo_surface_destroy(scan_tile);
    r->scan_pat_h = pat_h;
    snprintf(r->scan_color, sizeof(r->scan_color), "%.15s", color_hex);
    return r->scan_pat;
}

static cairo_surface_t *get_cached_noise_surface(HoloRenderer *r, int nw, int nh,
                                                 int noise_seed, double noise_alpha,
                                                 const char *color_hex,
                                                 double hr, double hg, double hb) {
    if (r->noise_surf &&
        r->noise_w == nw && r->noise_h == nh &&
        r->noise_seed_cached == noise_seed &&
        fabs(r->noise_alpha_cached - noise_alpha) < 1e-4 &&
        strcmp(r->noise_color, color_hex) == 0) {
        return r->noise_surf;
    }
    if (!r->noise_surf || r->noise_w != nw || r->noise_h != nh) {
        if (r->noise_surf) cairo_surface_destroy(r->noise_surf);
        r->noise_surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, nw, nh);
        if (cairo_surface_status(r->noise_surf) != CAIRO_STATUS_SUCCESS) {
            cairo_surface_destroy(r->noise_surf);
            r->noise_surf = NULL;
            return NULL;
        }
    }
    cairo_surface_flush(r->noise_surf);
    uint32_t *npx = (uint32_t *)cairo_image_surface_get_data(r->noise_surf);
    if (!npx) return NULL;
    uint32_t seed_mix = (uint32_t)noise_seed * 2654435761u;
    float n_alpha = (float)noise_alpha;
    for (int y = 0; y < nh; y++) {
        uint32_t row_h = seed_mix ^ ((uint32_t)y * 374761393u);
        uint32_t *row = npx + (size_t)y * (size_t)nw;
        for (int x = 0; x < nw; x++) {
            uint32_t hval = hash32(row_h ^ ((uint32_t)x * 668265263u));
            float v = (float)(hval & 0xFF) * (1.0f / 255.0f);
            float a = (1.2f * v - 0.45f) * n_alpha;
            if (a <= 0.0f) {
                row[x] = 0;
            } else {
                if (a > 1.0f) a = 1.0f;
                uint32_t oa  = (uint32_t)(a * 255.0f + 0.5f);
                uint32_t or_ = (uint32_t)(hr * a * 255.0f + 0.5f);
                uint32_t og  = (uint32_t)(hg * a * 255.0f + 0.5f);
                uint32_t ob  = (uint32_t)(hb * a * 255.0f + 0.5f);
                row[x] = (oa << 24) | (or_ << 16) | (og << 8) | ob;
            }
        }
    }
    cairo_surface_mark_dirty(r->noise_surf);
    r->noise_w = nw;
    r->noise_h = nh;
    r->noise_seed_cached = noise_seed;
    r->noise_alpha_cached = noise_alpha;
    snprintf(r->noise_color, sizeof(r->noise_color), "%.15s", color_hex);
    return r->noise_surf;
}

void holo_renderer_draw_frame(HoloRenderer *r, cairo_t *dst_cr,
                              const LogoProject *proj,
                              int target_w, int target_h,
                              double t, int noise_seed, int show_scan) {
    if (!r || !dst_cr || !proj || target_w <= 0 || target_h <= 0) return;

    HoloConfig cfg_local = proj->holo;
    holo_config_clamp(&cfg_local);
    const HoloConfig *cfg = &cfg_local;

    int W, H, bx0, by0, bw0, bh0;
    holo_get_base_layout(cfg->layout, &W, &H, &bx0, &by0, &bw0, &bh0);
    double scale = (double)target_w / (double)W;

    if (r->dirty || !r->holo_stack || r->width != target_w || r->height != target_h) {
        if (!rebuild_holo_stack(r, proj, target_w, target_h)) return;
    }

    int bx = r->bx, by = r->by, bw = r->bw, bh = r->bh;
    double hr = 0.369, hg = 0.965, hb = 1.0;
    double ar = 1.0, ag = 0.36, ab = 0.36;
    parse_hex_rgb(cfg->color, &hr, &hg, &hb);
    parse_hex_rgb(cfg->accent, &ar, &ag, &ab);

    if (!r->plan_valid || r->plan_seed != cfg->seed || r->plan_bands != cfg->bands ||
        r->plan_glitch != cfg->glitch || r->plan_layout != cfg->layout) {
        holo_make_plan(cfg, bx0, by0, bw0, bh0, &r->plan_cache);
        r->plan_seed = cfg->seed;
        r->plan_bands = cfg->bands;
        r->plan_glitch = cfg->glitch;
        r->plan_layout = cfg->layout;
        r->plan_valid = 1;
    }
    const HoloPlan *plan = &r->plan_cache;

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

    /* Stepped flicker opacity: group base #holo + glitch bands so flicker < 1.0
       matches SVG <g opacity="..."> without unshifted ghost bleed-through */
    double flicker = holo_discrete_double(plan->flicker, 10, plan->flicker_dur, t);
    int use_group = (flicker < 0.999 && plan->band_count > 0);
    if (use_group) {
        cairo_push_group(dst_cr);
    }

    cairo_set_source_surface(dst_cr, r->holo_stack, bx, by);
    if (use_group) cairo_paint(dst_cr);
    else           cairo_paint_with_alpha(dst_cr, flicker);

    for (int i = 0; i < plan->band_count; i++) {
        const GlitchBand *b = &plan->bands[i];
        int dx0 = holo_discrete_int(b->vals, b->n_vals, b->dur, t);
        double band_y = b->y * scale;
        double band_h = b->h * scale;
        double dx = dx0 * scale;

        cairo_save(dst_cr);
        cairo_rectangle(dst_cr, bx, band_y, bw, band_h);
        cairo_clip(dst_cr);

        /* Solid dark backing prevents ghosting behind shifted slice */
        cairo_set_source_rgb(dst_cr, 2.0 / 255.0, 9.0 / 255.0, 13.0 / 255.0);
        cairo_rectangle(dst_cr, bx, band_y, bw, band_h);
        cairo_fill(dst_cr);

        cairo_set_source_surface(dst_cr, r->holo_stack, bx + dx, by);
        cairo_paint(dst_cr);
        cairo_restore(dst_cr);
    }

    if (use_group) {
        cairo_pop_group_to_source(dst_cr);
        cairo_paint_with_alpha(dst_cr, flicker);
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

    /* Cached scanlines pattern */
    cairo_pattern_t *scan_pat = get_cached_scan_pattern(r, scale, cfg->color, hr, hg, hb);
    if (scan_pat) {
        cairo_set_source(dst_cr, scan_pat);
        cairo_rectangle(dst_cr, bx, by, bw, bh);
        cairo_fill(dst_cr);
    }

    /* Cached procedural static grain noise overlay */
    if (cfg->noise > 0.005) {
        int nw = bw > 800 ? bw / 2 : bw;
        int nh = bh > 800 ? bh / 2 : bh;
        if (nw < 1) nw = 1;
        if (nh < 1) nh = 1;
        cairo_surface_t *nsurf = get_cached_noise_surface(r, nw, nh, noise_seed, cfg->noise,
                                                          cfg->color, hr, hg, hb);
        if (nsurf) {
            cairo_save(dst_cr);
            cairo_translate(dst_cr, bx, by);
            cairo_scale(dst_cr, (double)bw / (double)nw, (double)bh / (double)nh);
            cairo_set_source_surface(dst_cr, nsurf, 0, 0);
            cairo_pattern_set_filter(cairo_get_source(dst_cr), CAIRO_FILTER_NEAREST);
            cairo_paint(dst_cr);
            cairo_restore(dst_cr);
        }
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

        cairo_set_source_rgba(dst_cr, hr, hg, hb, 0.35);
        cairo_set_line_width(dst_cr, 1.0);
        cairo_rectangle(dst_cr, bx0 + 0.5, by0 + 0.5, bw0 - 1.0, bh0 - 1.0);
        cairo_stroke(dst_cr);

        double right = bx0 + bw0;
        double bot = by0 + bh0;
        cairo_set_source_rgb(dst_cr, ar, ag, ab);
        cairo_set_line_width(dst_cr, 3.0);
        cairo_move_to(dst_cr, bx0, by0 + 20); cairo_line_to(dst_cr, bx0, by0); cairo_line_to(dst_cr, bx0 + 20, by0);
        cairo_move_to(dst_cr, right - 20, by0); cairo_line_to(dst_cr, right, by0); cairo_line_to(dst_cr, right, by0 + 20);
        cairo_move_to(dst_cr, bx0, bot - 20); cairo_line_to(dst_cr, bx0, bot); cairo_line_to(dst_cr, bx0 + 20, bot);
        cairo_move_to(dst_cr, right - 20, bot); cairo_line_to(dst_cr, right, bot); cairo_line_to(dst_cr, right, bot - 20);
        cairo_stroke(dst_cr);

        cairo_select_font_face(dst_cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(dst_cr, 14.0);
        cairo_set_source_rgb(dst_cr, ar, ag, ab);
        cairo_move_to(dst_cr, bx0, 62.0);
        cairo_show_text(dst_cr, cfg->header);

        cairo_set_font_size(dst_cr, 28.0);
        cairo_set_source_rgb(dst_cr, hr, hg, hb);
        cairo_move_to(dst_cr, bx0, 98.0);
        cairo_show_text(dst_cr, cfg->name);

        int sig = cfg->signal;
        int filled = (int)ceil((double)sig / 25.0);
        if (filled > 4) filled = 4;
        for (int i = 0; i < 4; i++) {
            double h = 8.0 + i * 6.0;
            cairo_set_source_rgba(dst_cr, ar, ag, ab, i < filled ? 0.9 : 0.2);
            cairo_rectangle(dst_cr, right - 52.0 + i * 13.0, 98.0 - h, 8.0, h);
            cairo_fill(dst_cr);
        }

        cairo_set_source_rgba(dst_cr, ar, ag, ab, 0.8);
        cairo_rectangle(dst_cr, bx0, bot + 10.0, round(bw0 * 0.48), 4.0);
        cairo_fill(dst_cr);
        cairo_set_source_rgba(dst_cr, ar, ag, ab, 0.35);
        cairo_rectangle(dst_cr, round(bx0 + bw0 * 0.5), bot + 10.0, round(bw0 * 0.14), 4.0);
        cairo_fill(dst_cr);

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
 * UTF-8 Safe PNG Exports (via cairo_surface_write_to_png_stream + g_fopen)
 * ========================================================================== */

static cairo_status_t png_stream_write_cb(void *closure, const unsigned char *data, unsigned int length) {
    FILE *f = (FILE *)closure;
    if (fwrite(data, 1, length, f) != length) {
        return CAIRO_STATUS_WRITE_ERROR;
    }
    return CAIRO_STATUS_SUCCESS;
}

int holo_write_surface_png_utf8(cairo_surface_t *surf, const char *path,
                                char *errbuf, size_t errsz) {
    if (!surf || !path) return 0;
    FILE *f = g_fopen(path, "wb");
    if (!f) {
        if (errbuf) snprintf(errbuf, errsz, "Cannot open PNG for writing: %s", path);
        return 0;
    }
    cairo_status_t st = cairo_surface_write_to_png_stream(surf, png_stream_write_cb, f);
    int close_err = (ferror(f) != 0);
    if (fclose(f) != 0) close_err = 1;
    if (st != CAIRO_STATUS_SUCCESS || close_err) {
        if (errbuf) snprintf(errbuf, errsz, "PNG write failed: %s", cairo_status_to_string(st));
        return 0;
    }
    return 1;
}

int export_raw_logo_png(const LogoProject *proj, int size, const char *path,
                        char *errbuf, size_t errsz) {
    if (!proj || !path) return 0;
    if (size < HOLO_MIN_SIZE) size = HOLO_MIN_SIZE;
    if (size > HOLO_MAX_SIZE) size = HOLO_MAX_SIZE;
    cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    if (cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surf);
        if (errbuf) snprintf(errbuf, errsz, "Out of memory allocating %dx%d PNG surface", size, size);
        return 0;
    }
    cairo_t *cr = cairo_create(surf);
    project_draw_logo_cairo(cr, proj, size, size, 1);
    cairo_destroy(cr);
    int ok = holo_write_surface_png_utf8(surf, path, errbuf, errsz);
    cairo_surface_destroy(surf);
    return ok;
}

int export_holocall_png(const LogoProject *proj, const char *path,
                        char *errbuf, size_t errsz) {
    if (!proj || !path) return 0;
    int w, h;
    holo_layout_dimensions(proj->holo.layout, proj->holo.size, &w, &h);
    cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    if (cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surf);
        if (errbuf) snprintf(errbuf, errsz, "Out of memory allocating %dx%d PNG surface", w, h);
        return 0;
    }
    cairo_t *cr = cairo_create(surf);

    HoloRenderer ren;
    holo_renderer_init(&ren);
    holo_renderer_draw_frame(&ren, cr, proj, w, h, 0.0, proj->holo.seed, 0);
    holo_renderer_free(&ren);
    cairo_destroy(cr);

    int ok = holo_write_surface_png_utf8(surf, path, errbuf, errsz);
    cairo_surface_destroy(surf);
    return ok;
}
