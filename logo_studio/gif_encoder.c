#include "holo_render.h"

#include <gio/gio.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline uint8_t clamp_u8(int v) {
    return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

/* ============================================================================
 * Built-in Pure-C GIF89a Fallback Encoder (zero external deps if no ffmpeg)
 * 63-color hologram-tuned palette + Bayer 4x4 + Diff Rect + LZW
 * ========================================================================== */

static int gif_lzw_write(FILE *f, const uint8_t *indices, size_t count, int min_code_size) {
    const int CC = 1 << min_code_size;
    const int EOI = CC + 1;
    const int TSIZE = 8192;
    const int MASK = TSIZE - 1;
    int32_t *keys = (int32_t *)malloc(TSIZE * sizeof(int32_t));
    int32_t *vals = (int32_t *)malloc(TSIZE * sizeof(int32_t));
    if (!keys || !vals) {
        free(keys); free(vals);
        return 0;
    }
    for (int i = 0; i < TSIZE; i++) keys[i] = -1;

    uint8_t block[255];
    int blen = 0;
    uint32_t bitbuf = 0;
    int bitcnt = 0;

    #define FLUSH_BLK() do { if (blen > 0) { fputc(blen, f); fwrite(block, 1, (size_t)blen, f); blen = 0; } } while (0)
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
        for (size_t i = 1; i < count; i++) {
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
    return ferror(f) == 0;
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

    HoloConfig cfg_local = proj->holo;
    holo_config_clamp(&cfg_local);
    const HoloConfig *cfg = &cfg_local;

    int w, h;
    holo_layout_dimensions(cfg->layout, cfg->gif_size, &w, &h);
    int fps = cfg->fps;
    int nframes = (int)lround(HOLO_LOOP_SEC * fps);
    if (nframes < 1) nframes = 1;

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

    size_t npix = (size_t)w * (size_t)h;
    uint8_t *cache = (uint8_t *)malloc(32768);
    uint8_t *prev  = (uint8_t *)calloc(npix, 1);
    uint8_t *curr  = (uint8_t *)calloc(npix, 1);
    uint8_t *rect  = (uint8_t *)calloc(npix, 1);
    if (!cache || !prev || !curr || !rect) {
        free(cache); free(prev); free(curr); free(rect);
        if (errbuf) snprintf(errbuf, errsz, "Out of memory allocating GIF buffers");
        return 0;
    }
    memset(cache, 255, 32768);

    cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    if (cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surf);
        free(cache); free(prev); free(curr); free(rect);
        if (errbuf) snprintf(errbuf, errsz, "Out of memory creating GIF frame surface");
        return 0;
    }

    FILE *f = g_fopen(path, "wb");
    if (!f) {
        cairo_surface_destroy(surf);
        free(cache); free(prev); free(curr); free(rect);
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

    cairo_t *cr = cairo_create(surf);
    HoloRenderer ren;
    holo_renderer_init(&ren);

    int ok = 1;
    for (int i = 0; i < nframes && ok; i++) {
        double t = (double)i / (double)fps;
        holo_renderer_draw_frame(&ren, cr, proj, w, h, t, cfg->seed + i / 10, 1);
        cairo_surface_flush(surf);

        const uint32_t *px = (const uint32_t *)cairo_image_surface_get_data(surf);
        if (!px) { ok = 0; break; }
        for (int y = 0; y < h; y++) {
            int brow = (y & 3) << 2;
            for (int x = 0; x < w; x++) {
                size_t idx = (size_t)y * (size_t)w + (size_t)x;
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
            memcpy(prev, curr, npix);
        } else {
            int minx = w, miny = h, maxx = -1, maxy = -1;
            for (int y = 0; y < h; y++) {
                for (int x = 0; x < w; x++) {
                    size_t idx = (size_t)y * (size_t)w + (size_t)x;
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
                size_t p = 0;
                for (int y = fy; y < fy + fh; y++) {
                    for (int x = fx; x < fx + fw; x++) {
                        size_t idx = (size_t)y * (size_t)w + (size_t)x;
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
        if (!gif_lzw_write(f, out_idx, (size_t)fw * (size_t)fh, 6)) ok = 0;

        if (progress_cb) progress_cb((double)(i + 1) / (double)nframes, userdata);
    }

    fputc(0x3B, f);
    if (ferror(f)) ok = 0;
    if (fclose(f) != 0) ok = 0;

    free(prev);
    free(curr);
    free(rect);
    free(cache);
    holo_renderer_free(&ren);
    cairo_destroy(cr);
    cairo_surface_destroy(surf);
    if (!ok && errbuf) {
        snprintf(errbuf, errsz, "GIF write failed: %s", path);
    }
    return ok;
}

/* Security (M-2): locate ffmpeg safely without searching untrusted CWD on Windows */
static char *find_ffmpeg_safe(void) {
#ifdef _WIN32
    /* 1. Check alongside holo_studio.exe first */
    char *exe_dir = holo_get_exe_dir(NULL);
    if (exe_dir) {
        char *cand = g_build_filename(exe_dir, "ffmpeg.exe", NULL);
        g_free(exe_dir);
        if (g_file_test(cand, G_FILE_TEST_IS_REGULAR)) {
            return cand;
        }
        g_free(cand);
    }
    /* 2. Search explicit absolute PATH directories only (skip empty / '.' / relative CWD) */
    const char *path_env = g_getenv("PATH");
    if (!path_env || !path_env[0]) return NULL;
    char **dirs = g_strsplit(path_env, ";", -1);
    char *found = NULL;
    for (int i = 0; dirs && dirs[i]; i++) {
        const char *d = dirs[i];
        if (!d[0] || !g_path_is_absolute(d)) continue;
        char *cand = g_build_filename(d, "ffmpeg.exe", NULL);
        if (g_file_test(cand, G_FILE_TEST_IS_REGULAR)) {
            found = cand;
            break;
        }
        g_free(cand);
    }
    g_strfreev(dirs);
    return found;
#else
    const char *path_env = g_getenv("PATH");
    if (!path_env || !path_env[0]) return NULL;
    char **dirs = g_strsplit(path_env, ":", -1);
    char *found = NULL;
    for (int i = 0; dirs && dirs[i]; i++) {
        const char *d = dirs[i];
        if (!d[0] || !g_path_is_absolute(d)) continue;
        char *cand = g_build_filename(d, "ffmpeg", NULL);
        if (g_file_test(cand, G_FILE_TEST_IS_EXECUTABLE) && !g_file_test(cand, G_FILE_TEST_IS_DIR)) {
            found = cand;
            break;
        }
        g_free(cand);
    }
    g_strfreev(dirs);
    return found;
#endif
}

/* Primary fast path: pipe raw BGRA frames directly to ffmpeg via GIO GSubprocess */
int export_holocall_gif(const LogoProject *proj, const char *path,
                        ExportProgressFn progress_cb, void *userdata,
                        char *errbuf, size_t errsz) {
    if (!proj || !path) return 0;
    char *ffmpeg_bin = find_ffmpeg_safe();
    if (!ffmpeg_bin) {
        return export_gif_builtin_fallback(proj, path, progress_cb, userdata, errbuf, errsz);
    }

    HoloConfig cfg_local = proj->holo;
    holo_config_clamp(&cfg_local);
    const HoloConfig *cfg = &cfg_local;

    int w, h;
    holo_layout_dimensions(cfg->layout, cfg->gif_size, &w, &h);
    int fps = cfg->fps;
    int nframes = (int)lround(HOLO_LOOP_SEC * fps);
    if (nframes < 1) nframes = 1;

    char size_arg[32], fps_arg[16];
    snprintf(size_arg, sizeof(size_arg), "%dx%d", w, h);
    snprintf(fps_arg, sizeof(fps_arg), "%d", fps);

    const char *vf =
        "split[a][b];[a]palettegen=max_colors=64:stats_mode=diff[p];"
        "[b][p]paletteuse=dither=bayer:bayer_scale=5:diff_mode=rectangle";

    /* Security (M-1): canonicalize path and force local file: protocol + gif muxer */
    char *abs_out = g_canonicalize_filename(path, NULL);
    char *file_url = g_strdup_printf("file:%s", abs_out ? abs_out : path);
    g_free(abs_out);

    GError *gerr = NULL;
    GSubprocess *proc = g_subprocess_new(
        G_SUBPROCESS_FLAGS_STDIN_PIPE, &gerr,
        ffmpeg_bin,
        "-y", "-loglevel", "error",
        "-f", "rawvideo", "-pix_fmt", "bgra",
        "-s", size_arg, "-r", fps_arg, "-i", "-",
        "-vf", vf, "-loop", "0",
        "-f", "gif", file_url,
        NULL);
    g_free(ffmpeg_bin);
    g_free(file_url);

    if (!proc) {
        if (gerr) g_error_free(gerr);
        return export_gif_builtin_fallback(proj, path, progress_cb, userdata, errbuf, errsz);
    }

    GOutputStream *stdin_stream = g_subprocess_get_stdin_pipe(proc);
    cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    if (cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surf);
        g_output_stream_close(stdin_stream, NULL, NULL);
        g_subprocess_force_exit(proc);
        g_object_unref(proc);
        if (errbuf) snprintf(errbuf, errsz, "Out of memory allocating GIF surface");
        return 0;
    }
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
        if (!data) { write_ok = 0; break; }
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
