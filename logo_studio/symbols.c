#include "symbols.h"
#include "project_io.h"

#include <glib.h>
#include <glib/gstdio.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static char *sym_dup_str(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *out = (char *)malloc(n);
    if (out) memcpy(out, s, n);
    return out;
}

/* ============================================================================
 * Model defaults, color helpers, Mulberry32 plan, and Undo/Redo history
 * ========================================================================== */

void holo_config_defaults(HoloConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->layout = LAYOUT_CALL;
    snprintf(cfg->name, sizeof(cfg->name), "UNKNOWN CALLER");
    snprintf(cfg->header, sizeof(cfg->header), "INCOMING CALL");
    snprintf(cfg->footer, sizeof(cfg->footer), "ENCRYPTED // NC-NET");
    cfg->signal = 87;
    snprintf(cfg->color, sizeof(cfg->color), "#5ef6ff");
    snprintf(cfg->accent, sizeof(cfg->accent), "#ff5c5c");
    cfg->fit = FIT_CONTAIN;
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
}

void logo_project_init_starter(LogoProject *proj) {
    logo_project_init_empty(proj);
    snprintf(proj->title, sizeof(proj->title), "Cyber Horizon Emblem");
    proj->holo.layout = LAYOUT_PFP;
    proj->holo.fit = FIT_CONTAIN;
    snprintf(proj->holo.name, sizeof(proj->holo.name), "CYBER HORIZON");

    /* Layer 0: Outer HUD Corner Brackets */
    Layer *l0 = &proj->layers[proj->layer_count++];
    layer_init_default(l0, "tech_brackets", "HUD Brackets");
    l0->sx = 215; l0->sy = 215;
    l0->opacity = 0.72;
    snprintf(l0->color, sizeof(l0->color), "#b0b0b0");

    /* Layer 1: Perspective Horizon Grid */
    Layer *l1 = &proj->layers[proj->layer_count++];
    layer_init_default(l1, "vapor_grid", "Horizon Grid");
    l1->x = 256; l1->y = 330;
    l1->sx = 185; l1->sy = 95;
    l1->opacity = 0.75;
    snprintf(l1->color, sizeof(l1->color), "#a8a8a8");

    /* Layer 2: Outrun Sliced Sun */
    Layer *l2 = &proj->layers[proj->layer_count++];
    layer_init_default(l2, "vapor_sun", "Outrun Sun");
    l2->x = 256; l2->y = 218;
    l2->sx = 135; l2->sy = 135;
    l2->opacity = 0.96;
    snprintf(l2->color, sizeof(l2->color), "#ffffff");

    /* Layer 3: Retrowave Mountain Peaks */
    Layer *l3 = &proj->layers[proj->layer_count++];
    layer_init_default(l3, "vapor_mountains", "Twin Peaks");
    l3->x = 256; l3->y = 290;
    l3->sx = 175; l3->sy = 82;
    l3->style = STYLE_BOTH;
    snprintf(l3->color, sizeof(l3->color), "#383838");
    snprintf(l3->stroke_color, sizeof(l3->stroke_color), "#ffffff");
    l3->stroke_width = 4.5;

    /* Layer 4: Aesthetic Sparkle Trio */
    Layer *l4 = &proj->layers[proj->layer_count++];
    layer_init_default(l4, "vapor_sparkles", "Sparkles");
    l4->x = 138; l4->y = 128;
    l4->sx = 46; l4->sy = 46;
    snprintf(l4->color, sizeof(l4->color), "#ffffff");

    proj->selected = 2; /* Outrun Sun selected */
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
    int ri = (int)lround(fmin(1.0, fmax(0.0, r)) * 255.0);
    int gi = (int)lround(fmin(1.0, fmax(0.0, g)) * 255.0);
    int bi = (int)lround(fmin(1.0, fmax(0.0, b)) * 255.0);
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

    int num_bands = cfg->bands < 0 ? 0 : (cfg->bands > MAX_BANDS ? MAX_BANDS : cfg->bands);
    int glitch_max = cfg->glitch < 0 ? 0 : cfg->glitch;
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

        /* Partial Fisher-Yates sample of range(1, n), k = min(2, n-1) */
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
    if (n <= 0) return 1.0;
    double m = fmod(t, dur);
    if (m < 0) m += dur;
    int idx = (int)((m / dur) * (double)n) % n;
    return vals[idx];
}

int holo_discrete_int(const int *vals, int n, double dur, double t) {
    if (n <= 0) return 0;
    double m = fmod(t, dur);
    if (m < 0) m += dur;
    int idx = (int)((m / dur) * (double)n) % n;
    return vals[idx];
}

void history_init(HistoryStack *h, const LogoProject *initial) {
    h->states[0] = *initial;
    h->count = 1;
    h->cursor = 0;
}

void history_push(HistoryStack *h, const LogoProject *state) {
    if (h->cursor < h->count - 1) {
        h->count = h->cursor + 1;
    }
    if (h->count >= MAX_HISTORY) {
        memmove(&h->states[0], &h->states[1], sizeof(LogoProject) * (MAX_HISTORY - 1));
        h->count = MAX_HISTORY - 1;
        h->cursor = h->count - 1;
    }
    h->states[h->count] = *state;
    h->cursor = h->count;
    h->count++;
}

int history_can_undo(const HistoryStack *h) { return h->cursor > 0; }
int history_can_redo(const HistoryStack *h) { return h->cursor < h->count - 1; }

int history_undo(HistoryStack *h, LogoProject *out) {
    if (!history_can_undo(h)) return 0;
    h->cursor--;
    *out = h->states[h->cursor];
    return 1;
}

int history_redo(HistoryStack *h, LogoProject *out) {
    if (!history_can_redo(h)) return 0;
    h->cursor++;
    *out = h->states[h->cursor];
    return 1;
}

/* ============================================================================
 * Modular Icon Pack Registry (loads .holopack.json bundles dynamically)
 * ========================================================================== */

static IconPack *g_packs = NULL;
static int       g_pack_count = 0;
static int       g_pack_cap = 0;
static char      g_user_packs_dir[1024] = "";

void icon_pack_free_contents(IconPack *pack) {
    if (!pack) return;
    free(pack->id);
    free(pack->name);
    free(pack->description);
    free(pack->author);
    free(pack->version);
    free(pack->source_path);
    if (pack->symbols) {
        for (int i = 0; i < pack->symbol_count; i++) {
            free(pack->symbols[i].id);
            free(pack->symbols[i].name);
            free(pack->symbols[i].pack_id);
            free(pack->symbols[i].fill_path);
            free(pack->symbols[i].stroke_path);
        }
        free(pack->symbols);
    }
    memset(pack, 0, sizeof(*pack));
}

void icon_packs_clear(void) {
    for (int i = 0; i < g_pack_count; i++) {
        icon_pack_free_contents(&g_packs[i]);
    }
    free(g_packs);
    g_packs = NULL;
    g_pack_count = 0;
    g_pack_cap = 0;
}

void icon_packs_set_user_dir(const char *dir_path) {
    if (dir_path && dir_path[0]) {
        snprintf(g_user_packs_dir, sizeof(g_user_packs_dir), "%s", dir_path);
    } else {
        g_user_packs_dir[0] = '\0';
    }
}

void icon_packs_get_user_dir(char *out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    if (g_user_packs_dir[0]) {
        snprintf(out, out_sz, "%s", g_user_packs_dir);
        return;
    }
    const char *env_dir = g_getenv("HOLO_USER_PACKS_DIR");
    if (env_dir && env_dir[0]) {
        snprintf(out, out_sz, "%s", env_dir);
        return;
    }
    char *def = g_build_filename(g_get_user_config_dir(), "holo_studio", "icon_packs", NULL);
    snprintf(out, out_sz, "%s", def);
    g_free(def);
}

static int cmp_icon_packs(const void *a, const void *b) {
    const IconPack *pa = (const IconPack *)a;
    const IconPack *pb = (const IconPack *)b;
    if (pa->order != pb->order) return (pa->order < pb->order) ? -1 : 1;
    if (pa->builtin != pb->builtin) return pa->builtin ? -1 : 1;
    int c = g_ascii_strcasecmp(pa->name ? pa->name : "", pb->name ? pb->name : "");
    if (c != 0) return c;
    return strcmp(pa->id ? pa->id : "", pb->id ? pb->id : "");
}

int icon_packs_register_take(IconPack *pack, char *errbuf, size_t errsz) {
    if (!pack || !pack->id || !pack->id[0]) {
        if (errbuf) snprintf(errbuf, errsz, "Cannot register icon pack without an id");
        return 0;
    }
    /* Replace existing pack with the same id if present */
    for (int i = 0; i < g_pack_count; i++) {
        if (strcmp(g_packs[i].id, pack->id) == 0) {
            icon_pack_free_contents(&g_packs[i]);
            g_packs[i] = *pack;
            memset(pack, 0, sizeof(*pack));
            qsort(g_packs, (size_t)g_pack_count, sizeof(IconPack), cmp_icon_packs);
            return 1;
        }
    }
    if (g_pack_count >= g_pack_cap) {
        int ncap = g_pack_cap > 0 ? g_pack_cap * 2 : 16;
        IconPack *np = (IconPack *)realloc(g_packs, (size_t)ncap * sizeof(IconPack));
        if (!np) {
            if (errbuf) snprintf(errbuf, errsz, "Out of memory registering icon pack");
            return 0;
        }
        g_packs = np;
        g_pack_cap = ncap;
    }
    g_packs[g_pack_count++] = *pack;
    memset(pack, 0, sizeof(*pack));
    qsort(g_packs, (size_t)g_pack_count, sizeof(IconPack), cmp_icon_packs);
    return 1;
}

static int cmp_cstr_ptr(const void *a, const void *b) {
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    return strcmp(sa, sb);
}

int icon_packs_load_dir(const char *dir_path, int builtin) {
    if (!dir_path || !dir_path[0]) return 0;
    GDir *dir = g_dir_open(dir_path, 0, NULL);
    if (!dir) return 0;

    char **files = NULL;
    int fcount = 0, fcap = 0;
    const char *fname;
    while ((fname = g_dir_read_name(dir)) != NULL) {
        size_t len = strlen(fname);
        if (len <= 5 || strcmp(fname + len - 5, ".json") != 0) continue;
        if (fcount >= fcap) {
            fcap = fcap > 0 ? fcap * 2 : 16;
            files = (char **)realloc(files, (size_t)fcap * sizeof(char *));
        }
        files[fcount++] = sym_dup_str(fname);
    }
    g_dir_close(dir);

    if (fcount > 1) {
        qsort(files, (size_t)fcount, sizeof(char *), cmp_cstr_ptr);
    }

    int loaded = 0;
    for (int i = 0; i < fcount; i++) {
        char *full = g_build_filename(dir_path, files[i], NULL);
        IconPack pack;
        char err[256];
        if (icon_pack_parse_json_file(full, &pack, err, sizeof(err))) {
            pack.builtin = builtin ? 1 : 0;
            if (icon_packs_register_take(&pack, err, sizeof(err))) {
                loaded++;
            } else {
                icon_pack_free_contents(&pack);
            }
        }
        g_free(full);
        free(files[i]);
    }
    free(files);
    return loaded;
}

int icon_packs_load_default(const char *argv0) {
    int total = 0;

    /* 1. Discover bundled icon_packs directory */
    int found_bundled = 0;
    const char *env_packs = g_getenv("HOLO_ICON_PACKS_DIR");
    if (env_packs && env_packs[0] && g_file_test(env_packs, G_FILE_TEST_IS_DIR)) {
        total += icon_packs_load_dir(env_packs, 1);
        found_bundled = 1;
    }

    if (!found_bundled && g_file_test("icon_packs", G_FILE_TEST_IS_DIR)) {
        total += icon_packs_load_dir("icon_packs", 1);
        found_bundled = 1;
    }

    if (!found_bundled && argv0 && argv0[0]) {
        char *resolved = g_path_is_absolute(argv0) || strchr(argv0, '/') || strchr(argv0, '\\')
            ? g_strdup(argv0)
            : g_find_program_in_path(argv0);
        if (resolved) {
            char *exe_dir = g_path_get_dirname(resolved);
            char *cand = g_build_filename(exe_dir, "icon_packs", NULL);
            if (g_file_test(cand, G_FILE_TEST_IS_DIR)) {
                total += icon_packs_load_dir(cand, 1);
                found_bundled = 1;
            }
            g_free(cand);
            g_free(exe_dir);
            g_free(resolved);
        }
    }

    if (!found_bundled && g_file_test("../icon_packs", G_FILE_TEST_IS_DIR)) {
        total += icon_packs_load_dir("../icon_packs", 1);
    }

    /* 2. Load user-imported icon packs (can add new packs or override built-ins) */
    char user_dir[1024];
    icon_packs_get_user_dir(user_dir, sizeof(user_dir));
    if (user_dir[0] && g_file_test(user_dir, G_FILE_TEST_IS_DIR)) {
        total += icon_packs_load_dir(user_dir, 0);
    }

    return total;
}

int icon_packs_count(void) {
    return g_pack_count;
}

const IconPack *icon_packs_get(int index) {
    if (index < 0 || index >= g_pack_count) return NULL;
    return &g_packs[index];
}

const IconPack *icon_packs_find(const char *pack_id) {
    if (!pack_id) return NULL;
    for (int i = 0; i < g_pack_count; i++) {
        if (strcmp(g_packs[i].id, pack_id) == 0) return &g_packs[i];
    }
    return NULL;
}

int icon_packs_set_enabled(const char *pack_id, int enabled) {
    if (!pack_id) return 0;
    for (int i = 0; i < g_pack_count; i++) {
        if (strcmp(g_packs[i].id, pack_id) == 0) {
            g_packs[i].enabled = enabled ? 1 : 0;
            return 1;
        }
    }
    return 0;
}

int icon_packs_remove(const char *pack_id, int delete_user_file, char *errbuf, size_t errsz) {
    if (!pack_id) return 0;
    for (int i = 0; i < g_pack_count; i++) {
        if (strcmp(g_packs[i].id, pack_id) == 0) {
            if (delete_user_file && !g_packs[i].builtin) {
                char user_dir[1024];
                icon_packs_get_user_dir(user_dir, sizeof(user_dir));
                char fname[128];
                snprintf(fname, sizeof(fname), "%s.holopack.json", g_packs[i].id);
                char *target = g_build_filename(user_dir, fname, NULL);
                if (g_file_test(target, G_FILE_TEST_IS_REGULAR)) {
                    g_remove(target);
                }
                g_free(target);
            }
            icon_pack_free_contents(&g_packs[i]);
            if (i + 1 < g_pack_count) {
                memmove(&g_packs[i], &g_packs[i + 1], (size_t)(g_pack_count - i - 1) * sizeof(IconPack));
            }
            g_pack_count--;
            return 1;
        }
    }
    if (errbuf) snprintf(errbuf, errsz, "Icon pack not found: %s", pack_id);
    return 0;
}

int icon_pack_import_file(const char *path, int persist_to_user_dir,
                          char *out_pack_id, size_t out_id_sz,
                          char *errbuf, size_t errsz) {
    IconPack pack;
    if (!icon_pack_parse_json_file(path, &pack, errbuf, errsz)) {
        return 0;
    }
    pack.builtin = 0;

    if (persist_to_user_dir) {
        char user_dir[1024];
        icon_packs_get_user_dir(user_dir, sizeof(user_dir));
        if (g_mkdir_with_parents(user_dir, 0755) != 0) {
            if (errbuf) snprintf(errbuf, errsz, "Cannot create user icon packs directory: %s", user_dir);
            icon_pack_free_contents(&pack);
            return 0;
        }
        char fname[128];
        snprintf(fname, sizeof(fname), "%s.holopack.json", pack.id);
        char *dest = g_build_filename(user_dir, fname, NULL);
        if (!icon_pack_write_json_file(&pack, dest, errbuf, errsz)) {
            g_free(dest);
            icon_pack_free_contents(&pack);
            return 0;
        }
        free(pack.source_path);
        pack.source_path = sym_dup_str(dest);
        g_free(dest);
    }

    if (out_pack_id && out_id_sz > 0) {
        snprintf(out_pack_id, out_id_sz, "%s", pack.id);
    }

    if (!icon_packs_register_take(&pack, errbuf, errsz)) {
        icon_pack_free_contents(&pack);
        return 0;
    }
    return 1;
}

int icon_pack_export_file(const char *pack_id, const char *path, char *errbuf, size_t errsz) {
    const IconPack *pack = icon_packs_find(pack_id);
    if (!pack) {
        if (errbuf) snprintf(errbuf, errsz, "Icon pack not found: %s", pack_id ? pack_id : "(null)");
        return 0;
    }
    return icon_pack_write_json_file(pack, path, errbuf, errsz);
}

int symbols_count(void) {
    int total = 0;
    for (int p = 0; p < g_pack_count; p++) {
        total += g_packs[p].symbol_count;
    }
    return total;
}

const SymbolDef *symbols_get(int index) {
    if (index < 0) return NULL;
    int off = 0;
    for (int p = 0; p < g_pack_count; p++) {
        if (index < off + g_packs[p].symbol_count) {
            return &g_packs[p].symbols[index - off];
        }
        off += g_packs[p].symbol_count;
    }
    return NULL;
}

const SymbolDef *symbols_find(const char *id) {
    if (!id) return NULL;
    for (int p = 0; p < g_pack_count; p++) {
        for (int i = 0; i < g_packs[p].symbol_count; i++) {
            if (strcmp(g_packs[p].symbols[i].id, id) == 0) {
                return &g_packs[p].symbols[i];
            }
        }
    }
    return NULL;
}

/* ============================================================================
 * Compact SVG path parser -> Cairo (M/m, L/l, H/h, V/v, C/c, Q/q, Z/z)
 * ========================================================================== */

static void skip_sep(const char **p) {
    while (**p && (isspace((unsigned char)**p) || **p == ',')) (*p)++;
}

static int read_num(const char **p, double *out) {
    skip_sep(p);
    if (!**p) return 0;
    char *end = NULL;
    double v = strtod(*p, &end);
    if (end == *p) return 0;
    *p = end;
    *out = v;
    return 1;
}

void cairo_append_svg_path(cairo_t *cr, const char *d) {
    if (!d || !*d) return;
    const char *p = d;
    char cmd = 0;
    double cx = 0, cy = 0, sx = 0, sy = 0;

    while (*p) {
        skip_sep(&p);
        if (!*p) break;
        if (isalpha((unsigned char)*p)) {
            cmd = *p++;
        } else if (!cmd) {
            break;
        }

        if (cmd == 'Z' || cmd == 'z') {
            cairo_close_path(cr);
            cx = sx; cy = sy;
            cmd = 0;
        } else if (cmd == 'M' || cmd == 'm') {
            double x, y;
            if (!read_num(&p, &x) || !read_num(&p, &y)) break;
            if (cmd == 'm') { x += cx; y += cy; }
            cairo_move_to(cr, x, y);
            cx = sx = x; cy = sy = y;
            cmd = (cmd == 'M') ? 'L' : 'l';
        } else if (cmd == 'L' || cmd == 'l') {
            double x, y;
            if (!read_num(&p, &x) || !read_num(&p, &y)) break;
            if (cmd == 'l') { x += cx; y += cy; }
            cairo_line_to(cr, x, y);
            cx = x; cy = y;
        } else if (cmd == 'H' || cmd == 'h') {
            double x;
            if (!read_num(&p, &x)) break;
            if (cmd == 'h') x += cx;
            cairo_line_to(cr, x, cy);
            cx = x;
        } else if (cmd == 'V' || cmd == 'v') {
            double y;
            if (!read_num(&p, &y)) break;
            if (cmd == 'v') y += cy;
            cairo_line_to(cr, cx, y);
            cy = y;
        } else if (cmd == 'C' || cmd == 'c') {
            double x1, y1, x2, y2, x, y;
            if (!read_num(&p, &x1) || !read_num(&p, &y1) ||
                !read_num(&p, &x2) || !read_num(&p, &y2) ||
                !read_num(&p, &x)  || !read_num(&p, &y)) break;
            if (cmd == 'c') {
                x1 += cx; y1 += cy;
                x2 += cx; y2 += cy;
                x  += cx; y  += cy;
            }
            cairo_curve_to(cr, x1, y1, x2, y2, x, y);
            cx = x; cy = y;
        } else if (cmd == 'Q' || cmd == 'q') {
            double qx, qy, x, y;
            if (!read_num(&p, &qx) || !read_num(&p, &qy) ||
                !read_num(&p, &x)  || !read_num(&p, &y)) break;
            if (cmd == 'q') {
                qx += cx; qy += cy;
                x  += cx; y  += cy;
            }
            /* Elevate quadratic Bezier to cubic */
            double c1x = cx + (2.0 / 3.0) * (qx - cx);
            double c1y = cy + (2.0 / 3.0) * (qy - cy);
            double c2x = x  + (2.0 / 3.0) * (qx - x);
            double c2y = y  + (2.0 / 3.0) * (qy - y);
            cairo_curve_to(cr, c1x, c1y, c2x, c2y, x, y);
            cx = x; cy = y;
        } else {
            p++;
        }
    }
}

void symbol_draw_cairo(cairo_t *cr, const SymbolDef *sym, LayerStyle style,
                       double r, double g, double b,
                       double sr, double sg, double sb,
                       double stroke_w_norm, double alpha) {
    if (!sym) return;
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_MITER);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);

    if (sym->fill_path && sym->fill_path[0]) {
        cairo_new_path(cr);
        cairo_append_svg_path(cr, sym->fill_path);
        cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);

        if (style == STYLE_FILL) {
            cairo_set_source_rgba(cr, r, g, b, alpha);
            cairo_fill(cr);
        } else if (style == STYLE_OUTLINE) {
            cairo_set_source_rgba(cr, r, g, b, alpha);
            cairo_set_line_width(cr, stroke_w_norm);
            cairo_stroke(cr);
        } else { /* STYLE_BOTH */
            cairo_set_source_rgba(cr, r, g, b, alpha);
            cairo_fill_preserve(cr);
            cairo_set_source_rgba(cr, sr, sg, sb, alpha);
            cairo_set_line_width(cr, stroke_w_norm);
            cairo_stroke(cr);
        }
    }

    if (sym->stroke_path && sym->stroke_path[0]) {
        cairo_new_path(cr);
        cairo_append_svg_path(cr, sym->stroke_path);
        double sw = sym->default_stroke > 0 ? sym->default_stroke : stroke_w_norm;
        if (style == STYLE_OUTLINE) sw = fmax(2.5, stroke_w_norm);
        else if (style == STYLE_BOTH) {
            /* Keep detail lines crisp using stroke color if symbol has fill_path, else primary */
            if (sym->fill_path && sym->fill_path[0]) {
                cairo_set_source_rgba(cr, sr, sg, sb, alpha);
            } else {
                cairo_set_source_rgba(cr, r, g, b, alpha);
            }
            cairo_set_line_width(cr, sw);
            cairo_stroke(cr);
            return;
        }
        cairo_set_source_rgba(cr, r, g, b, alpha);
        cairo_set_line_width(cr, sw);
        cairo_stroke(cr);
    }
}

void layer_draw_cairo(cairo_t *cr, const Layer *layer) {
    if (!layer || !layer->visible || layer->opacity <= 0.001) return;

    double r = 1.0, g = 1.0, b = 1.0;
    double sr = 0.0, sg = 0.0, sb = 0.0;
    parse_hex_rgb(layer->color, &r, &g, &b);
    parse_hex_rgb(layer->stroke_color, &sr, &sg, &sb);

    cairo_save(cr);
    cairo_translate(cr, layer->x, layer->y);
    cairo_rotate(cr, layer->angle * (M_PI / 180.0));
    double sx = (layer->sx < 1.0 ? 1.0 : layer->sx) * (layer->flip_h ? -1.0 : 1.0);
    double sy = (layer->sy < 1.0 ? 1.0 : layer->sy) * (layer->flip_v ? -1.0 : 1.0);

    if (strcmp(layer->symbol_id, "text") == 0) {
        const char *txt = layer->text[0] ? layer->text : "CYBER";
        cairo_scale(cr, sx / 100.0, sy / 100.0);
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 92.0);
        cairo_text_extents_t ext;
        cairo_text_extents(cr, txt, &ext);
        double tx = -(ext.x_bearing + ext.width * 0.5);
        double ty = -(ext.y_bearing + ext.height * 0.5);
        cairo_move_to(cr, tx, ty);
        cairo_text_path(cr, txt);
        double avg_s = (fabs(sx) + fabs(sy)) * 0.5;
        double sw_norm = (layer->stroke_width * 100.0) / (avg_s > 1.0 ? avg_s : 1.0);

        if (layer->style == STYLE_FILL) {
            cairo_set_source_rgba(cr, r, g, b, layer->opacity);
            cairo_fill(cr);
        } else if (layer->style == STYLE_OUTLINE) {
            cairo_set_source_rgba(cr, r, g, b, layer->opacity);
            cairo_set_line_width(cr, sw_norm);
            cairo_stroke(cr);
        } else {
            cairo_set_source_rgba(cr, r, g, b, layer->opacity);
            cairo_fill_preserve(cr);
            cairo_set_source_rgba(cr, sr, sg, sb, layer->opacity);
            cairo_set_line_width(cr, sw_norm);
            cairo_stroke(cr);
        }
        cairo_restore(cr);
        return;
    }

    const SymbolDef *sym = symbols_find(layer->symbol_id);
    if (!sym) sym = symbols_get(0);
    if (!sym) {
        cairo_restore(cr);
        return;
    }

    cairo_scale(cr, sx / 100.0, sy / 100.0);
    double avg_s = (fabs(sx) + fabs(sy)) * 0.5;
    double sw_norm = (layer->stroke_width * 100.0) / (avg_s > 1.0 ? avg_s : 1.0);
    symbol_draw_cairo(cr, sym, layer->style, r, g, b, sr, sg, sb, sw_norm, layer->opacity);
    cairo_restore(cr);
}

void project_draw_logo_cairo(cairo_t *cr, const LogoProject *proj, int w, int h, int draw_bg) {
    cairo_save(cr);
    if (draw_bg && proj->bg_color[0]) {
        double r, g, b;
        if (parse_hex_rgb(proj->bg_color, &r, &g, &b)) {
            cairo_set_source_rgb(cr, r, g, b);
            cairo_paint(cr);
        }
    }
    double scale_x = (double)w / (double)LOGO_CANVAS_SIZE;
    double scale_y = (double)h / (double)LOGO_CANVAS_SIZE;
    cairo_scale(cr, scale_x, scale_y);
    for (int i = 0; i < proj->layer_count; i++) {
        layer_draw_cairo(cr, &proj->layers[i]);
    }
    cairo_restore(cr);
}

int project_hit_test(const LogoProject *proj, double cx, double cy) {
    for (int i = proj->layer_count - 1; i >= 0; i--) {
        const Layer *l = &proj->layers[i];
        if (!l->visible || l->locked) continue;
        /* Transform click point into layer local [-100..+100] coordinates */
        double dx = cx - l->x;
        double dy = cy - l->y;
        double rad = -l->angle * (M_PI / 180.0);
        double cs = cos(rad), sn = sin(rad);
        double lx = dx * cs - dy * sn;
        double ly = dx * sn + dy * cs;
        double sx = l->sx < 8.0 ? 8.0 : l->sx;
        double sy = l->sy < 8.0 ? 8.0 : l->sy;
        double nx = lx / sx;
        double ny = ly / sy;
        if (fabs(nx) <= 1.02 && fabs(ny) <= 1.02) {
            return i;
        }
    }
    return -1;
}
