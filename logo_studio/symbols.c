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
 * Encapsulated PackRegistry with O(1) symbol hash map & flat array index
 * ========================================================================== */

struct PackRegistry {
    IconPack        *packs;
    int              pack_count;
    int              pack_cap;
    GHashTable      *sym_map;       /* const char* id -> const SymbolDef* */
    const SymbolDef **flat_syms;    /* flat array across all packs */
    int              flat_count;
};

static PackRegistry *g_default_reg = NULL;
static char         *g_user_packs_dir = NULL;

static PackRegistry *default_reg(void) {
    if (!g_default_reg) {
        g_default_reg = pack_registry_new();
    }
    return g_default_reg;
}

void icon_pack_free_contents(IconPack *pack) {
    if (!pack) return;
    free(pack->id);
    free(pack->name);
    free(pack->description);
    free(pack->author);
    free(pack->version);
    free(pack->license);
    free(pack->source_url);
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

static int cmp_icon_packs(const void *a, const void *b) {
    const IconPack *pa = (const IconPack *)a;
    const IconPack *pb = (const IconPack *)b;
    if (pa->order != pb->order) return (pa->order < pb->order) ? -1 : 1;
    if (pa->builtin != pb->builtin) return pa->builtin ? -1 : 1;
    int c = g_ascii_strcasecmp(pa->name ? pa->name : "", pb->name ? pb->name : "");
    if (c != 0) return c;
    return strcmp(pa->id ? pa->id : "", pb->id ? pb->id : "");
}

static void pack_registry_rebuild_index(PackRegistry *reg) {
    if (!reg) return;
    if (reg->pack_count > 1) {
        qsort(reg->packs, (size_t)reg->pack_count, sizeof(IconPack), cmp_icon_packs);
    }
    if (reg->sym_map) {
        g_hash_table_remove_all(reg->sym_map);
    } else {
        reg->sym_map = g_hash_table_new(g_str_hash, g_str_equal);
    }

    int total = 0;
    for (int p = 0; p < reg->pack_count; p++) {
        total += reg->packs[p].symbol_count;
    }

    free(reg->flat_syms);
    reg->flat_syms = NULL;
    reg->flat_count = 0;
    if (total <= 0) return;

    reg->flat_syms = (const SymbolDef **)malloc((size_t)total * sizeof(const SymbolDef *));
    if (!reg->flat_syms) return;

    int idx = 0;
    for (int p = 0; p < reg->pack_count; p++) {
        for (int i = 0; i < reg->packs[p].symbol_count; i++) {
            const SymbolDef *s = &reg->packs[p].symbols[i];
            reg->flat_syms[idx++] = s;
            if (s->id && !g_hash_table_contains(reg->sym_map, s->id)) {
                g_hash_table_insert(reg->sym_map, s->id, (gpointer)s);
            }
        }
    }
    reg->flat_count = idx;
}

PackRegistry *pack_registry_new(void) {
    PackRegistry *reg = (PackRegistry *)calloc(1, sizeof(PackRegistry));
    if (reg) {
        reg->sym_map = g_hash_table_new(g_str_hash, g_str_equal);
    }
    return reg;
}

void pack_registry_clear(PackRegistry *reg) {
    if (!reg) return;
    for (int i = 0; i < reg->pack_count; i++) {
        icon_pack_free_contents(&reg->packs[i]);
    }
    free(reg->packs);
    reg->packs = NULL;
    reg->pack_count = 0;
    reg->pack_cap = 0;
    free(reg->flat_syms);
    reg->flat_syms = NULL;
    reg->flat_count = 0;
    if (reg->sym_map) {
        g_hash_table_remove_all(reg->sym_map);
    }
}

void pack_registry_free(PackRegistry *reg) {
    if (!reg) return;
    pack_registry_clear(reg);
    if (reg->sym_map) {
        g_hash_table_destroy(reg->sym_map);
        reg->sym_map = NULL;
    }
    free(reg);
}

static int pack_registry_insert_no_reindex(PackRegistry *reg, IconPack *pack,
                                           char *errbuf, size_t errsz) {
    if (!reg || !pack || !pack->id || !pack->id[0]) {
        if (errbuf) snprintf(errbuf, errsz, "Cannot register icon pack without an id");
        return 0;
    }
    for (int i = 0; i < reg->pack_count; i++) {
        if (strcmp(reg->packs[i].id, pack->id) == 0) {
            /* Security (M-2): disallow custom/user packs from shadowing built-in packs */
            if (reg->packs[i].builtin && !pack->builtin) {
                if (errbuf) {
                    snprintf(errbuf, errsz,
                             "Cannot override built-in icon pack '%s' with a custom pack",
                             pack->id);
                }
                return 0;
            }
            icon_pack_free_contents(&reg->packs[i]);
            reg->packs[i] = *pack;
            memset(pack, 0, sizeof(*pack));
            return 1;
        }
    }
    if (reg->pack_count >= reg->pack_cap) {
        int ncap = reg->pack_cap > 0 ? reg->pack_cap * 2 : 16;
        IconPack *np = (IconPack *)realloc(reg->packs, (size_t)ncap * sizeof(IconPack));
        if (!np) {
            if (errbuf) snprintf(errbuf, errsz, "Out of memory registering icon pack");
            return 0;
        }
        reg->packs = np;
        reg->pack_cap = ncap;
    }
    reg->packs[reg->pack_count++] = *pack;
    memset(pack, 0, sizeof(*pack));
    return 1;
}

int pack_registry_register_take(PackRegistry *reg, IconPack *pack, char *errbuf, size_t errsz) {
    if (!pack_registry_insert_no_reindex(reg, pack, errbuf, errsz)) return 0;
    pack_registry_rebuild_index(reg);
    return 1;
}

int pack_registry_count(const PackRegistry *reg) {
    return reg ? reg->pack_count : 0;
}

const IconPack *pack_registry_get(const PackRegistry *reg, int index) {
    if (!reg || index < 0 || index >= reg->pack_count) return NULL;
    return &reg->packs[index];
}

const IconPack *pack_registry_find(const PackRegistry *reg, const char *pack_id) {
    if (!reg || !pack_id) return NULL;
    for (int i = 0; i < reg->pack_count; i++) {
        if (strcmp(reg->packs[i].id, pack_id) == 0) return &reg->packs[i];
    }
    return NULL;
}

const SymbolDef *pack_registry_find_symbol(const PackRegistry *reg, const char *id) {
    if (!reg || !id || !reg->sym_map) return NULL;
    return (const SymbolDef *)g_hash_table_lookup(reg->sym_map, id);
}

int pack_registry_symbol_count(const PackRegistry *reg) {
    return reg ? reg->flat_count : 0;
}

const SymbolDef *pack_registry_get_symbol(const PackRegistry *reg, int index) {
    if (!reg || index < 0 || index >= reg->flat_count || !reg->flat_syms) return NULL;
    return reg->flat_syms[index];
}

/* ---- Default registry wrappers ---- */

void icon_packs_clear(void) {
    if (g_default_reg) {
        pack_registry_clear(g_default_reg);
    }
}

void icon_packs_set_user_dir(const char *dir_path) {
    g_free(g_user_packs_dir);
    g_user_packs_dir = (dir_path && dir_path[0]) ? g_strdup(dir_path) : NULL;
}

static char *icon_packs_dup_user_dir(void) {
    if (g_user_packs_dir && g_user_packs_dir[0]) {
        return g_strdup(g_user_packs_dir);
    }
    const char *env_dir = g_getenv("HOLO_USER_PACKS_DIR");
    if (env_dir && env_dir[0]) {
        return g_strdup(env_dir);
    }
    return g_build_filename(g_get_user_config_dir(), "holo_studio", "icon_packs", NULL);
}

void icon_packs_get_user_dir(char *out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    char *dir = icon_packs_dup_user_dir();
    snprintf(out, out_sz, "%s", dir ? dir : "");
    g_free(dir);
}

int icon_packs_register_take(IconPack *pack, char *errbuf, size_t errsz) {
    return pack_registry_register_take(default_reg(), pack, errbuf, errsz);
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
            int ncap = fcap > 0 ? fcap * 2 : 16;
            char **nf = (char **)realloc(files, (size_t)ncap * sizeof(char *));
            if (!nf) break;
            files = nf;
            fcap = ncap;
        }
        char *dup = sym_dup_str(fname);
        if (!dup) break;
        files[fcount++] = dup;
    }
    g_dir_close(dir);

    if (fcount > 1) {
        qsort(files, (size_t)fcount, sizeof(char *), cmp_cstr_ptr);
    }

    PackRegistry *reg = default_reg();
    int loaded = 0;
    for (int i = 0; i < fcount; i++) {
        char *full = g_build_filename(dir_path, files[i], NULL);
        IconPack pack;
        char err[256];
        if (icon_pack_parse_json_file(full, &pack, err, sizeof(err))) {
            pack.builtin = builtin ? 1 : 0;
            if (pack_registry_insert_no_reindex(reg, &pack, err, sizeof(err))) {
                loaded++;
            } else {
                fprintf(stderr, "warning: skipping icon pack %s: %s\n", full, err);
                icon_pack_free_contents(&pack);
            }
        } else {
            fprintf(stderr, "warning: ignoring invalid icon pack %s: %s\n", full, err);
        }
        g_free(full);
        free(files[i]);
    }
    free(files);
    if (loaded > 0) {
        pack_registry_rebuild_index(reg);
    }
    return loaded;
}

int icon_packs_load_default(const char *argv0) {
    int total = 0;

    /* 1. Discover bundled icon_packs directory relative to executable (never untrusted CWD) */
    char *bundled = holo_find_bundled_dir(argv0, "HOLO_ICON_PACKS_DIR", "icon_packs");
    if (bundled) {
        total += icon_packs_load_dir(bundled, 1);
        g_free(bundled);
    }

    /* 2. Load user-imported icon packs (cannot shadow built-in pack IDs) */
    char *user_dir = icon_packs_dup_user_dir();
    if (user_dir && user_dir[0] && g_file_test(user_dir, G_FILE_TEST_IS_DIR)) {
        total += icon_packs_load_dir(user_dir, 0);
    }
    g_free(user_dir);

    return total;
}

int icon_packs_count(void) {
    return pack_registry_count(g_default_reg);
}

const IconPack *icon_packs_get(int index) {
    return pack_registry_get(g_default_reg, index);
}

const IconPack *icon_packs_find(const char *pack_id) {
    return pack_registry_find(g_default_reg, pack_id);
}

int icon_packs_set_enabled(const char *pack_id, int enabled) {
    if (!pack_id || !g_default_reg) return 0;
    for (int i = 0; i < g_default_reg->pack_count; i++) {
        if (strcmp(g_default_reg->packs[i].id, pack_id) == 0) {
            g_default_reg->packs[i].enabled = enabled ? 1 : 0;
            return 1;
        }
    }
    return 0;
}

int icon_packs_remove(const char *pack_id, int delete_user_file, char *errbuf, size_t errsz) {
    if (!pack_id || !g_default_reg) {
        if (errbuf) snprintf(errbuf, errsz, "Icon pack not found: %s", pack_id ? pack_id : "(null)");
        return 0;
    }
    PackRegistry *reg = g_default_reg;
    for (int i = 0; i < reg->pack_count; i++) {
        if (strcmp(reg->packs[i].id, pack_id) == 0) {
            if (delete_user_file && !reg->packs[i].builtin) {
                char *user_dir = icon_packs_dup_user_dir();
                char *fname = g_strdup_printf("%s.holopack.json", reg->packs[i].id);
                char *target = g_build_filename(user_dir, fname, NULL);
                if (g_file_test(target, G_FILE_TEST_IS_REGULAR)) {
                    g_remove(target);
                }
                g_free(target);
                g_free(fname);
                g_free(user_dir);
            }
            icon_pack_free_contents(&reg->packs[i]);
            if (i + 1 < reg->pack_count) {
                memmove(&reg->packs[i], &reg->packs[i + 1],
                        (size_t)(reg->pack_count - i - 1) * sizeof(IconPack));
            }
            reg->pack_count--;
            pack_registry_rebuild_index(reg);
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

    /* Reject built-in pack shadowing BEFORE persisting to disk */
    const IconPack *existing = icon_packs_find(pack.id);
    if (existing && existing->builtin) {
        if (errbuf) {
            snprintf(errbuf, errsz,
                     "Cannot import pack '%s': conflicts with a built-in pack ID",
                     pack.id);
        }
        icon_pack_free_contents(&pack);
        return 0;
    }

    if (persist_to_user_dir) {
        char *user_dir = icon_packs_dup_user_dir();
        if (!user_dir || g_mkdir_with_parents(user_dir, 0755) != 0) {
            if (errbuf) snprintf(errbuf, errsz, "Cannot create user icon packs directory");
            g_free(user_dir);
            icon_pack_free_contents(&pack);
            return 0;
        }
        char *fname = g_strdup_printf("%s.holopack.json", pack.id);
        char *dest = g_build_filename(user_dir, fname, NULL);
        g_free(fname);
        g_free(user_dir);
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
    return pack_registry_symbol_count(g_default_reg);
}

const SymbolDef *symbols_get(int index) {
    return pack_registry_get_symbol(g_default_reg, index);
}

const SymbolDef *symbols_find(const char *id) {
    return pack_registry_find_symbol(g_default_reg, id);
}

/* ============================================================================
 * Provenance helpers (Human-made vs AI-generated)
 * ========================================================================== */

const char *symbol_origin_to_str(SymbolOrigin o) {
    switch (o) {
        case ORIGIN_HUMAN: return "human";
        case ORIGIN_AI:    return "ai";
        default:           return "unknown";
    }
}

const char *symbol_origin_badge(SymbolOrigin o) {
    switch (o) {
        case ORIGIN_HUMAN: return "HUMAN";
        case ORIGIN_AI:    return "AI";
        default:           return "?";
    }
}

const char *symbol_origin_label(SymbolOrigin o) {
    switch (o) {
        case ORIGIN_HUMAN: return "Human-made";
        case ORIGIN_AI:    return "AI-generated";
        default:           return "Origin unspecified";
    }
}

int symbol_origin_parse(const char *s, SymbolOrigin *out) {
    if (!s || !out) return 0;
    if (g_ascii_strcasecmp(s, "human") == 0)   { *out = ORIGIN_HUMAN;   return 1; }
    if (g_ascii_strcasecmp(s, "ai") == 0)      { *out = ORIGIN_AI;      return 1; }
    if (g_ascii_strcasecmp(s, "unknown") == 0) { *out = ORIGIN_UNKNOWN; return 1; }
    return 0;
}

void icon_pack_count_origins(const IconPack *pack, int *n_human, int *n_ai, int *n_unknown) {
    int h = 0, a = 0, u = 0;
    if (pack) {
        for (int i = 0; i < pack->symbol_count; i++) {
            switch (pack->symbols[i].origin) {
                case ORIGIN_HUMAN: h++; break;
                case ORIGIN_AI:    a++; break;
                default:           u++; break;
            }
        }
    }
    if (n_human)   *n_human = h;
    if (n_ai)      *n_ai = a;
    if (n_unknown) *n_unknown = u;
}

void icon_pack_format_origin_summary(const IconPack *pack, char *out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    int h = 0, a = 0, u = 0;
    icon_pack_count_origins(pack, &h, &a, &u);
    if (h > 0 && a == 0 && u == 0) {
        snprintf(out, out_sz, "human");
    } else if (a > 0 && h == 0 && u == 0) {
        snprintf(out, out_sz, "ai");
    } else if (u > 0 && h == 0 && a == 0) {
        snprintf(out, out_sz, "unknown");
    } else if (u == 0) {
        snprintf(out, out_sz, "mixed(%dh,%da)", h, a);
    } else {
        snprintf(out, out_sz, "mixed(%dh,%da,%du)", h, a, u);
    }
}

/* ============================================================================
 * Hardened SVG path validator & parser -> Cairo
 * Supports M/m, L/l, H/h, V/v, C/c, S/s, Q/q, T/t, A/a, Z/z (zero OOB reads)
 * ========================================================================== */

int svg_path_is_safe(const char *d) {
    if (!d || !*d) return 0;
    for (const unsigned char *p = (const unsigned char *)d; *p; p++) {
        unsigned char c = *p;
        if ((c >= '0' && c <= '9') || c == '.' || c == ',' || c == '+' || c == '-' ||
            c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == 'e' || c == 'E' ||
            c == 'M' || c == 'm' || c == 'L' || c == 'l' ||
            c == 'H' || c == 'h' || c == 'V' || c == 'v' ||
            c == 'C' || c == 'c' || c == 'S' || c == 's' ||
            c == 'Q' || c == 'q' || c == 'T' || c == 't' ||
            c == 'A' || c == 'a' || c == 'Z' || c == 'z') {
            continue;
        }
        return 0;
    }
    return 1;
}

static void skip_sep(const char **p) {
    while (**p && (isspace((unsigned char)**p) || **p == ',')) (*p)++;
}

static int read_num(const char **p, double *out) {
    skip_sep(p);
    if (!**p) return 0;
    char c = **p;
    if (!(isdigit((unsigned char)c) || c == '+' || c == '-' || c == '.')) return 0;
    char *end = NULL;
    double v = strtod(*p, &end);
    if (end == *p || !isfinite(v)) return 0;
    *p = end;
    *out = v;
    return 1;
}

static int read_flag(const char **p, int *out) {
    skip_sep(p);
    if (**p == '0' || **p == '1') {
        *out = (**p == '1') ? 1 : 0;
        (*p)++;
        return 1;
    }
    return 0;
}

static double vec_angle(double ux, double uy, double vx, double vy) {
    double dot = ux * vx + uy * vy;
    double mag = hypot(ux, uy) * hypot(vx, vy);
    if (mag < 1e-12) return 0.0;
    double c = dot / mag;
    if (c < -1.0) c = -1.0;
    if (c > 1.0) c = 1.0;
    double ang = acos(c);
    if (ux * vy - uy * vx < 0.0) ang = -ang;
    return ang;
}

/* W3C SVG 1.1 Appendix F.6 elliptical arc -> cubic Bezier segments */
static void cairo_svg_arc_to(cairo_t *cr, double x1, double y1,
                             double rx, double ry, double phi_deg,
                             int large_arc, int sweep, double x2, double y2) {
    if (fabs(x1 - x2) < 1e-9 && fabs(y1 - y2) < 1e-9) return;
    rx = fabs(rx);
    ry = fabs(ry);
    if (rx < 1e-9 || ry < 1e-9) {
        cairo_line_to(cr, x2, y2);
        return;
    }
    double phi = fmod(phi_deg, 360.0) * (M_PI / 180.0);
    double cos_p = cos(phi), sin_p = sin(phi);
    double dx2 = (x1 - x2) * 0.5, dy2 = (y1 - y2) * 0.5;
    double x1p = cos_p * dx2 + sin_p * dy2;
    double y1p = -sin_p * dx2 + cos_p * dy2;

    double rx_sq = rx * rx, ry_sq = ry * ry;
    double x1p_sq = x1p * x1p, y1p_sq = y1p * y1p;
    double lam = x1p_sq / rx_sq + y1p_sq / ry_sq;
    if (lam > 1.0) {
        double s = sqrt(lam);
        rx *= s; ry *= s;
        rx_sq = rx * rx; ry_sq = ry * ry;
    }

    double num = rx_sq * ry_sq - rx_sq * y1p_sq - ry_sq * x1p_sq;
    if (num < 0.0) num = 0.0;
    double den = rx_sq * y1p_sq + ry_sq * x1p_sq;
    double coef = (den > 1e-12) ? sqrt(num / den) : 0.0;
    if (large_arc == sweep) coef = -coef;

    double cxp = coef * (rx * y1p / ry);
    double cyp = coef * (-ry * x1p / rx);
    double cx = cos_p * cxp - sin_p * cyp + (x1 + x2) * 0.5;
    double cy = sin_p * cxp + cos_p * cyp + (y1 + y2) * 0.5;

    double ux = (x1p - cxp) / rx, uy = (y1p - cyp) / ry;
    double vx = (-x1p - cxp) / rx, vy = (-y1p - cyp) / ry;
    double theta1 = vec_angle(1.0, 0.0, ux, uy);
    double dtheta = vec_angle(ux, uy, vx, vy);
    if (!sweep && dtheta > 0.0) dtheta -= 2.0 * M_PI;
    else if (sweep && dtheta < 0.0) dtheta += 2.0 * M_PI;

    int n_segs = (int)ceil(fabs(dtheta) / (M_PI * 0.5));
    if (n_segs < 1) n_segs = 1;
    if (n_segs > 8) n_segs = 8;
    double delta = dtheta / n_segs;
    double alpha = (4.0 / 3.0) * tan(delta * 0.25);

    double t = theta1;
    for (int i = 0; i < n_segs; i++) {
        double t2 = t + delta;
        double ct1 = cos(t), st1 = sin(t);
        double ct2 = cos(t2), st2 = sin(t2);

        double p1x = rx * (ct1 - alpha * st1), p1y = ry * (st1 + alpha * ct1);
        double p2x = rx * (ct2 + alpha * st2), p2y = ry * (st2 - alpha * ct2);
        double ex  = rx * ct2,                 ey  = ry * st2;

        double c1x = cos_p * p1x - sin_p * p1y + cx;
        double c1y = sin_p * p1x + cos_p * p1y + cy;
        double c2x = cos_p * p2x - sin_p * p2y + cx;
        double c2y = sin_p * p2x + cos_p * p2y + cy;
        double ex2 = cos_p * ex  - sin_p * ey  + cx;
        double ey2 = sin_p * ex  + cos_p * ey  + cy;
        cairo_curve_to(cr, c1x, c1y, c2x, c2y, ex2, ey2);
        t = t2;
    }
}

void cairo_append_svg_path(cairo_t *cr, const char *d) {
    if (!cr || !d || !*d) return;
    const char *p = d;
    char cmd = 0;
    char prev_cmd = 0;
    double cx = 0, cy = 0, sx = 0, sy = 0;
    double last_ctrl_x = 0, last_ctrl_y = 0;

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
            prev_cmd = cmd;
            cmd = 0;
        } else if (cmd == 'M' || cmd == 'm') {
            double x, y;
            if (!read_num(&p, &x) || !read_num(&p, &y)) break;
            if (cmd == 'm') { x += cx; y += cy; }
            cairo_move_to(cr, x, y);
            cx = sx = x; cy = sy = y;
            prev_cmd = cmd;
            cmd = (cmd == 'M') ? 'L' : 'l';
        } else if (cmd == 'L' || cmd == 'l') {
            double x, y;
            if (!read_num(&p, &x) || !read_num(&p, &y)) break;
            if (cmd == 'l') { x += cx; y += cy; }
            cairo_line_to(cr, x, y);
            cx = x; cy = y;
            prev_cmd = cmd;
        } else if (cmd == 'H' || cmd == 'h') {
            double x;
            if (!read_num(&p, &x)) break;
            if (cmd == 'h') x += cx;
            cairo_line_to(cr, x, cy);
            cx = x;
            prev_cmd = cmd;
        } else if (cmd == 'V' || cmd == 'v') {
            double y;
            if (!read_num(&p, &y)) break;
            if (cmd == 'v') y += cy;
            cairo_line_to(cr, cx, y);
            cy = y;
            prev_cmd = cmd;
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
            last_ctrl_x = x2; last_ctrl_y = y2;
            cx = x; cy = y;
            prev_cmd = cmd;
        } else if (cmd == 'S' || cmd == 's') {
            double x2, y2, x, y;
            if (!read_num(&p, &x2) || !read_num(&p, &y2) ||
                !read_num(&p, &x)  || !read_num(&p, &y)) break;
            if (cmd == 's') {
                x2 += cx; y2 += cy;
                x  += cx; y  += cy;
            }
            double x1 = cx, y1 = cy;
            if (prev_cmd == 'C' || prev_cmd == 'c' || prev_cmd == 'S' || prev_cmd == 's') {
                x1 = 2.0 * cx - last_ctrl_x;
                y1 = 2.0 * cy - last_ctrl_y;
            }
            cairo_curve_to(cr, x1, y1, x2, y2, x, y);
            last_ctrl_x = x2; last_ctrl_y = y2;
            cx = x; cy = y;
            prev_cmd = cmd;
        } else if (cmd == 'Q' || cmd == 'q') {
            double qx, qy, x, y;
            if (!read_num(&p, &qx) || !read_num(&p, &qy) ||
                !read_num(&p, &x)  || !read_num(&p, &y)) break;
            if (cmd == 'q') {
                qx += cx; qy += cy;
                x  += cx; y  += cy;
            }
            double c1x = cx + (2.0 / 3.0) * (qx - cx);
            double c1y = cy + (2.0 / 3.0) * (qy - cy);
            double c2x = x  + (2.0 / 3.0) * (qx - x);
            double c2y = y  + (2.0 / 3.0) * (qy - y);
            cairo_curve_to(cr, c1x, c1y, c2x, c2y, x, y);
            last_ctrl_x = qx; last_ctrl_y = qy;
            cx = x; cy = y;
            prev_cmd = cmd;
        } else if (cmd == 'T' || cmd == 't') {
            double x, y;
            if (!read_num(&p, &x) || !read_num(&p, &y)) break;
            if (cmd == 't') { x += cx; y += cy; }
            double qx = cx, qy = cy;
            if (prev_cmd == 'Q' || prev_cmd == 'q' || prev_cmd == 'T' || prev_cmd == 't') {
                qx = 2.0 * cx - last_ctrl_x;
                qy = 2.0 * cy - last_ctrl_y;
            }
            double c1x = cx + (2.0 / 3.0) * (qx - cx);
            double c1y = cy + (2.0 / 3.0) * (qy - cy);
            double c2x = x  + (2.0 / 3.0) * (qx - x);
            double c2y = y  + (2.0 / 3.0) * (qy - y);
            cairo_curve_to(cr, c1x, c1y, c2x, c2y, x, y);
            last_ctrl_x = qx; last_ctrl_y = qy;
            cx = x; cy = y;
            prev_cmd = cmd;
        } else if (cmd == 'A' || cmd == 'a') {
            double rx, ry, rot, x, y;
            int laf, sf;
            if (!read_num(&p, &rx) || !read_num(&p, &ry) || !read_num(&p, &rot) ||
                !read_flag(&p, &laf) || !read_flag(&p, &sf) ||
                !read_num(&p, &x) || !read_num(&p, &y)) break;
            if (cmd == 'a') { x += cx; y += cy; }
            cairo_svg_arc_to(cr, cx, cy, rx, ry, rot, laf, sf, x, y);
            cx = x; cy = y;
            prev_cmd = cmd;
        } else {
            /* Security (H-2): never advance past NUL terminator on unknown command */
            break;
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
    if (!cr || !proj || w <= 0 || h <= 0) return;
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
    if (!proj) return -1;
    for (int i = proj->layer_count - 1; i >= 0; i--) {
        const Layer *l = &proj->layers[i];
        if (!l->visible || l->locked) continue;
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
