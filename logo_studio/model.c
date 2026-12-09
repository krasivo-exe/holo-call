#include "model.h"
#include "symbols.h"

#include <glib.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

static double clamp_finite_dbl(double v, double lo, double hi, double fallback) {
    if (!isfinite(v)) return fallback;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static int clamp_int(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

void holo_config_defaults(HoloConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->layout = LAYOUT_CALL;
    snprintf(cfg->name, sizeof(cfg->name), "UNKNOWN CALLER");
    snprintf(cfg->header, sizeof(cfg->header), "INCOMING CALL");
    snprintf(cfg->footer, sizeof(cfg->footer), "ENCRYPTED // NC-NET");
    cfg->signal = 87;
    snprintf(cfg->color, sizeof(cfg->color), "#5ef6ff");
    snprintf(cfg->accent, sizeof(cfg->accent), "#ff5c5c");
    /* Matches holocall.py & studio.html canonical default ("cover") */
    cfg->fit = FIT_COVER;
    cfg->contrast = 1.3;
    cfg->glow = 3.0;
    cfg->chroma = 5.0;
    cfg->glitch = 22;
    cfg->bands = 3;
    cfg->noise = 0.35;
    cfg->seed = 7;
    cfg->size = 1024;
    cfg->gif_size = 400;
    cfg->fps = 12;
}

void holo_config_clamp(HoloConfig *cfg) {
    if (!cfg) return;
    cfg->signal   = clamp_int(cfg->signal, 0, 100);
    cfg->contrast = clamp_finite_dbl(cfg->contrast, HOLO_MIN_CONTRAST, HOLO_MAX_CONTRAST, 1.3);
    cfg->glow     = clamp_finite_dbl(cfg->glow, 0.0, HOLO_MAX_GLOW, 3.0);
    cfg->chroma   = clamp_finite_dbl(cfg->chroma, 0.0, HOLO_MAX_CHROMA, 5.0);
    cfg->glitch   = clamp_int(cfg->glitch, 0, HOLO_MAX_GLITCH);
    cfg->bands    = clamp_int(cfg->bands, 0, HOLO_MAX_BANDS);
    cfg->noise    = clamp_finite_dbl(cfg->noise, 0.0, 1.0, 0.35);
    cfg->size     = clamp_int(cfg->size, HOLO_MIN_SIZE, HOLO_MAX_SIZE);
    cfg->gif_size = clamp_int(cfg->gif_size, HOLO_MIN_GIF_SIZE, HOLO_MAX_GIF_SIZE);
    cfg->fps      = clamp_int(cfg->fps, HOLO_MIN_FPS, HOLO_MAX_FPS);

    double r, g, b;
    if (!parse_hex_rgb(cfg->color, &r, &g, &b)) {
        snprintf(cfg->color, sizeof(cfg->color), "#5ef6ff");
    } else {
        format_hex_rgb(r, g, b, cfg->color);
    }
    if (!parse_hex_rgb(cfg->accent, &r, &g, &b)) {
        snprintf(cfg->accent, sizeof(cfg->accent), "#ff5c5c");
    } else {
        format_hex_rgb(r, g, b, cfg->accent);
    }
}

void layer_init_default(Layer *layer, const char *symbol_id, const char *display_name) {
    memset(layer, 0, sizeof(*layer));
    snprintf(layer->symbol_id, sizeof(layer->symbol_id), "%s", symbol_id ? symbol_id : "common_star5");
    snprintf(layer->name, sizeof(layer->name), "%s", display_name ? display_name : "Layer");
    layer->text[0] = '\0';
    layer->x = LOGO_CANVAS_SIZE * 0.5;
    layer->y = LOGO_CANVAS_SIZE * 0.5;
    layer->sx = 120.0;
    layer->sy = 120.0;
    layer->angle = 0.0;
    layer->flip_h = 0;
    layer->flip_v = 0;
    const SymbolDef *sym = symbols_find(layer->symbol_id);
    layer->style = (sym && sym->default_outline) ? STYLE_OUTLINE : STYLE_FILL;
    snprintf(layer->color, sizeof(layer->color), "#ffffff");
    snprintf(layer->stroke_color, sizeof(layer->stroke_color), "#000000");
    layer->stroke_width = 6.0;
    layer->opacity = 1.0;
    layer->visible = 1;
    layer->locked = 0;
}

void logo_project_init_empty(LogoProject *proj) {
    memset(proj, 0, sizeof(*proj));
    snprintf(proj->title, sizeof(proj->title), "Untitled Emblem");
    proj->canvas_w = LOGO_CANVAS_SIZE;
    proj->canvas_h = LOGO_CANVAS_SIZE;
    proj->bg_color[0] = '\0';
    proj->layer_count = 0;
    proj->selected = -1;
    holo_config_defaults(&proj->holo);
    /* Emblem editor projects default to contain so circular PFP masks never clip logos */
    proj->holo.fit = FIT_CONTAIN;
}

void logo_project_init_starter(LogoProject *proj) {
    logo_project_init_empty(proj);
    snprintf(proj->title, sizeof(proj->title), "Cyber Horizon Emblem");
    proj->holo.layout = LAYOUT_PFP;
    proj->holo.fit = FIT_CONTAIN;
    snprintf(proj->holo.name, sizeof(proj->holo.name), "CYBER HORIZON");

    Layer *l0 = &proj->layers[proj->layer_count++];
    layer_init_default(l0, "tech_brackets", "HUD Brackets");
    l0->sx = 215; l0->sy = 215;
    l0->opacity = 0.72;
    snprintf(l0->color, sizeof(l0->color), "#b0b0b0");

    Layer *l1 = &proj->layers[proj->layer_count++];
    layer_init_default(l1, "vapor_grid", "Horizon Grid");
    l1->x = 256; l1->y = 330;
    l1->sx = 185; l1->sy = 95;
    l1->opacity = 0.75;
    snprintf(l1->color, sizeof(l1->color), "#a8a8a8");

    Layer *l2 = &proj->layers[proj->layer_count++];
    layer_init_default(l2, "vapor_sun", "Outrun Sun");
    l2->x = 256; l2->y = 218;
    l2->sx = 135; l2->sy = 135;
    l2->opacity = 0.96;
    snprintf(l2->color, sizeof(l2->color), "#ffffff");

    Layer *l3 = &proj->layers[proj->layer_count++];
    layer_init_default(l3, "vapor_mountains", "Twin Peaks");
    l3->x = 256; l3->y = 290;
    l3->sx = 175; l3->sy = 82;
    l3->style = STYLE_BOTH;
    snprintf(l3->color, sizeof(l3->color), "#383838");
    snprintf(l3->stroke_color, sizeof(l3->stroke_color), "#ffffff");
    l3->stroke_width = 4.5;

    Layer *l4 = &proj->layers[proj->layer_count++];
    layer_init_default(l4, "vapor_sparkles", "Sparkles");
    l4->x = 138; l4->y = 128;
    l4->sx = 46; l4->sy = 46;
    snprintf(l4->color, sizeof(l4->color), "#ffffff");

    proj->selected = 2;
}

static int dbl_eq(double a, double b) {
    return fabs(a - b) <= 1e-6;
}

int logo_project_equals(const LogoProject *a, const LogoProject *b) {
    if (!a || !b) return 0;
    if (a->canvas_w != b->canvas_w || a->canvas_h != b->canvas_h ||
        a->layer_count != b->layer_count || a->selected != b->selected) {
        return 0;
    }
    if (strcmp(a->title, b->title) != 0 || strcmp(a->bg_color, b->bg_color) != 0) {
        return 0;
    }
    const HoloConfig *ha = &a->holo, *hb = &b->holo;
    if (ha->layout != hb->layout || ha->fit != hb->fit ||
        ha->signal != hb->signal || ha->glitch != hb->glitch ||
        ha->bands != hb->bands || ha->seed != hb->seed ||
        ha->size != hb->size || ha->gif_size != hb->gif_size || ha->fps != hb->fps ||
        !dbl_eq(ha->contrast, hb->contrast) || !dbl_eq(ha->glow, hb->glow) ||
        !dbl_eq(ha->chroma, hb->chroma) || !dbl_eq(ha->noise, hb->noise) ||
        strcmp(ha->name, hb->name) != 0 || strcmp(ha->header, hb->header) != 0 ||
        strcmp(ha->footer, hb->footer) != 0 || strcmp(ha->color, hb->color) != 0 ||
        strcmp(ha->accent, hb->accent) != 0) {
        return 0;
    }
    for (int i = 0; i < a->layer_count; i++) {
        const Layer *la = &a->layers[i], *lb = &b->layers[i];
        if (strcmp(la->symbol_id, lb->symbol_id) != 0 ||
            strcmp(la->name, lb->name) != 0 ||
            strcmp(la->text, lb->text) != 0 ||
            strcmp(la->color, lb->color) != 0 ||
            strcmp(la->stroke_color, lb->stroke_color) != 0 ||
            la->flip_h != lb->flip_h || la->flip_v != lb->flip_v ||
            la->style != lb->style || la->visible != lb->visible || la->locked != lb->locked ||
            !dbl_eq(la->x, lb->x) || !dbl_eq(la->y, lb->y) ||
            !dbl_eq(la->sx, lb->sx) || !dbl_eq(la->sy, lb->sy) ||
            !dbl_eq(la->angle, lb->angle) || !dbl_eq(la->stroke_width, lb->stroke_width) ||
            !dbl_eq(la->opacity, lb->opacity)) {
            return 0;
        }
    }
    return 1;
}

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

int parse_hex_rgb(const char *hex, double *r, double *g, double *b) {
    if (!hex) return 0;
    while (*hex && isspace((unsigned char)*hex)) hex++;
    if (*hex == '#') hex++;
    size_t len = strlen(hex);
    while (len > 0 && isspace((unsigned char)hex[len - 1])) len--;
    if (len == 3) {
        int r0 = hex_nibble(hex[0]), g0 = hex_nibble(hex[1]), b0 = hex_nibble(hex[2]);
        if (r0 < 0 || g0 < 0 || b0 < 0) return 0;
        *r = (r0 * 17) / 255.0;
        *g = (g0 * 17) / 255.0;
        *b = (b0 * 17) / 255.0;
        return 1;
    }
    if (len == 6) {
        int v[6];
        for (int i = 0; i < 6; i++) {
            v[i] = hex_nibble(hex[i]);
            if (v[i] < 0) return 0;
        }
        *r = (v[0] * 16 + v[1]) / 255.0;
        *g = (v[2] * 16 + v[3]) / 255.0;
        *b = (v[4] * 16 + v[5]) / 255.0;
        return 1;
    }
    return 0;
}

void format_hex_rgb(double r, double g, double b, char out[16]) {
    int ri = (int)lround(fmin(1.0, fmax(0.0, isfinite(r) ? r : 0.0)) * 255.0);
    int gi = (int)lround(fmin(1.0, fmax(0.0, isfinite(g) ? g : 0.0)) * 255.0);
    int bi = (int)lround(fmin(1.0, fmax(0.0, isfinite(b) ? b : 0.0)) * 255.0);
    snprintf(out, 16, "#%02x%02x%02x", ri, gi, bi);
}

/* Matches holocall.py's make_plan() & studio.html's makePlan() bit-for-bit */
void holo_make_plan(const HoloConfig *cfg, int bx, int by, int bw, int bh, HoloPlan *plan) {
    (void)bx;
    (void)bw;
    static const double DURS[3] = {0.8, 1.0, 2.0};
    static const double BASE_FLICKER[10] = {1.0, 1.0, 0.9, 1.0, 1.0, 0.65, 1.0, 0.95, 1.0, 1.0};

    Mulberry32 rng;
    m32_init(&rng, cfg->seed);

    int num_bands = clamp_int(cfg->bands, 0, HOLO_MAX_BANDS);
    int glitch_max = clamp_int(cfg->glitch, 0, HOLO_MAX_GLITCH);
    plan->band_count = num_bands;

    for (int b = 0; b < num_bands; b++) {
        GlitchBand *gb = &plan->bands[b];
        int h = m32_randint(&rng, (int)(bh * 0.03), (int)(bh * 0.12));
        if (h < 1) h = 1;
        int y = m32_randint(&rng, by, by + bh - h);
        int n = m32_randint(&rng, 4, 8);
        gb->y = y;
        gb->h = h;
        gb->n_vals = n;
        for (int i = 0; i < n; i++) gb->vals[i] = 0;

        int pool[16];
        int plen = n - 1;
        for (int i = 0; i < plen; i++) pool[i] = i + 1;
        int k = plen < 2 ? plen : 2;
        for (int i = 0; i < k; i++) {
            int j = i + (int)(m32_rand(&rng) * (double)(plen - i));
            int tmp = pool[i]; pool[i] = pool[j]; pool[j] = tmp;
        }
        for (int i = 0; i < k; i++) {
            int idx = pool[i];
            int sign = (int)(m32_rand(&rng) * 2.0) == 0 ? -1 : 1;
            int mag = 0;
            if (glitch_max > 0) {
                int lo = glitch_max / 3;
                if (lo < 3) lo = 3;
                int hi = glitch_max < 4 ? 4 : glitch_max;
                mag = m32_randint(&rng, lo, hi);
            }
            gb->vals[idx] = sign * mag;
        }
        gb->dur = DURS[(int)(m32_rand(&rng) * 3.0)];
    }

    for (int i = 0; i < 10; i++) plan->flicker[i] = BASE_FLICKER[i];
    for (int i = 9; i > 0; i--) {
        int j = (int)(m32_rand(&rng) * (double)(i + 1));
        double tmp = plan->flicker[i];
        plan->flicker[i] = plan->flicker[j];
        plan->flicker[j] = tmp;
    }
    plan->flicker_dur = 2.0;
}

double holo_discrete_double(const double *vals, int n, double dur, double t) {
    if (n <= 0 || dur <= 0.0) return 1.0;
    double m = fmod(t, dur);
    if (m < 0) m += dur;
    int idx = (int)((m / dur) * (double)n) % n;
    return vals[idx];
}

int holo_discrete_int(const int *vals, int n, double dur, double t) {
    if (n <= 0 || dur <= 0.0) return 0;
    double m = fmod(t, dur);
    if (m < 0) m += dur;
    int idx = (int)((m / dur) * (double)n) % n;
    return vals[idx];
}

/* ============================================================================
 * Heap-backed ring buffer Undo/Redo HistoryStack
 * ========================================================================== */

static int history_phys(const HistoryStack *h, int logical_idx) {
    return (h->head + logical_idx) % h->cap;
}

void history_init(HistoryStack *h, const LogoProject *initial) {
    if (!h) return;
    if (!h->slots || h->cap <= 0) {
        h->cap = MAX_HISTORY;
        h->slots = (LogoProject *)calloc((size_t)h->cap, sizeof(LogoProject));
        h->revs  = (uint64_t *)calloc((size_t)h->cap, sizeof(uint64_t));
    }
    h->head = 0;
    h->count = 0;
    h->cursor = 0;
    if (h->next_rev == 0) h->next_rev = 1;
    if (h->slots && h->revs && initial) {
        h->slots[0] = *initial;
        h->revs[0] = h->next_rev++;
        h->count = 1;
        h->cursor = 0;
    }
}

void history_free(HistoryStack *h) {
    if (!h) return;
    free(h->slots);
    free(h->revs);
    memset(h, 0, sizeof(*h));
}

void history_push(HistoryStack *h, const LogoProject *state) {
    if (!h || !state || !h->slots || !h->revs || h->cap <= 0) return;
    if (h->count > 0 && h->cursor < h->count - 1) {
        h->count = h->cursor + 1;
    }
    if (h->count >= h->cap) {
        /* Advance head (O(1) ring overwrite of oldest entry, zero memmove) */
        h->head = (h->head + 1) % h->cap;
        h->count = h->cap - 1;
        h->cursor = h->count - 1;
    }
    int idx = history_phys(h, h->count);
    h->slots[idx] = *state;
    h->revs[idx] = h->next_rev++;
    h->cursor = h->count;
    h->count++;
}

int history_can_undo(const HistoryStack *h) { return h && h->slots && h->cursor > 0; }
int history_can_redo(const HistoryStack *h) { return h && h->slots && h->cursor < h->count - 1; }

int history_undo(HistoryStack *h, LogoProject *out) {
    if (!history_can_undo(h) || !out) return 0;
    h->cursor--;
    *out = h->slots[history_phys(h, h->cursor)];
    return 1;
}

int history_redo(HistoryStack *h, LogoProject *out) {
    if (!history_can_redo(h) || !out) return 0;
    h->cursor++;
    *out = h->slots[history_phys(h, h->cursor)];
    return 1;
}

uint64_t history_current_rev(const HistoryStack *h) {
    if (!h || !h->revs || h->count <= 0) return 0;
    return h->revs[history_phys(h, h->cursor)];
}

/* ============================================================================
 * Exe-relative bundled resource discovery (secure: never prefers untrusted CWD)
 * ========================================================================== */

char *holo_get_exe_dir(const char *argv0) {
#ifdef _WIN32
    wchar_t wbuf[32768];
    DWORD n = GetModuleFileNameW(NULL, wbuf, 32768);
    if (n > 0 && n < 32768) {
        char *utf8 = g_utf16_to_utf8(wbuf, -1, NULL, NULL, NULL);
        if (utf8) {
            char *dir = g_path_get_dirname(utf8);
            g_free(utf8);
            return dir;
        }
    }
#else
    char *self_exe = g_file_read_link("/proc/self/exe", NULL);
    if (self_exe) {
        char *dir = g_path_get_dirname(self_exe);
        g_free(self_exe);
        return dir;
    }
#endif
    if (argv0 && argv0[0]) {
        char *resolved = (g_path_is_absolute(argv0) || strchr(argv0, '/') || strchr(argv0, '\\'))
            ? g_canonicalize_filename(argv0, NULL)
            : g_find_program_in_path(argv0);
        if (resolved) {
            char *dir = g_path_get_dirname(resolved);
            g_free(resolved);
            return dir;
        }
    }
    return NULL;
}

char *holo_find_bundled_dir(const char *argv0, const char *env_var, const char *subdir) {
    if (env_var && env_var[0]) {
        const char *env_val = g_getenv(env_var);
        if (env_val && env_val[0] && g_file_test(env_val, G_FILE_TEST_IS_DIR)) {
            return g_strdup(env_val);
        }
    }

    /* Always check executable-relative directories FIRST to prevent untrusted CWD hijacking */
    char *exe_dir = holo_get_exe_dir(argv0);
    if (exe_dir) {
        char *cand = g_build_filename(exe_dir, subdir, NULL);
        if (g_file_test(cand, G_FILE_TEST_IS_DIR)) {
            g_free(exe_dir);
            return cand;
        }
        g_free(cand);

        /* Support binaries placed in a subdirectory like build/ or bin/ */
        char *parent = g_path_get_dirname(exe_dir);
        if (parent) {
            char *cand2 = g_build_filename(parent, subdir, NULL);
            if (g_file_test(cand2, G_FILE_TEST_IS_DIR)) {
                g_free(parent);
                g_free(exe_dir);
                return cand2;
            }
            g_free(cand2);
            g_free(parent);
        }
        g_free(exe_dir);
    }

    return NULL;
}
